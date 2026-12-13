const path = require("path");
require("dotenv").config({ path: path.resolve(__dirname, ".env") });
const express = require("express");
const cors = require("cors");
const { ethers } = require("ethers");
const fs = require("fs");
const crypto = require("crypto");

// ═══════════════════════════════════════════════════════════════
//  Configuration
// ═══════════════════════════════════════════════════════════════
const PORT = process.env.PORT || 3000;
const GANACHE_URL = process.env.GANACHE_URL || "http://127.0.0.1:7545";
const CONTRACT_ADDRESS = process.env.CONTRACT_ADDRESS;

// Admin credentials
const ADMIN_USERNAME = process.env.ADMIN_USERNAME || "saurabh";
const ADMIN_PASSWORD = process.env.ADMIN_PASSWORD || "admin123";

// Device secret for ESP32 vote authentication
const DEVICE_SECRET = process.env.DEVICE_SECRET || "voting-esp32-secret-key-2024";

if (!CONTRACT_ADDRESS || CONTRACT_ADDRESS === "PASTE_YOUR_CONTRACT_ADDRESS_HERE") {
  console.error("Missing CONTRACT_ADDRESS in server/.env");
  console.error("Run  'node blockchain/deploy.js'  first, then paste the address into .env");
  process.exit(1);
}

// ═══════════════════════════════════════════════════════════════
//  Blockchain Setup
// ═══════════════════════════════════════════════════════════════
const provider = new ethers.providers.JsonRpcProvider(GANACHE_URL);

// Load ABI from the artifact produced by deploy.js
const artifactPath = path.resolve(__dirname, "..", "blockchain", "artifacts", "Voting.json");
if (!fs.existsSync(artifactPath)) {
  console.error("ABI artifact not found at:", artifactPath);
  console.error("Run  'node blockchain/deploy.js'  first.");
  process.exit(1);
}
const { abi } = JSON.parse(fs.readFileSync(artifactPath, "utf8"));

// We'll initialize the contract with signer after connecting
let votingContract;

async function initContract() {
  // Use Ganache's first unlocked account (no private key needed)
  const accounts = await provider.listAccounts();
  const signer = provider.getSigner(accounts[0]);
  votingContract = new ethers.Contract(CONTRACT_ADDRESS, abi, signer);
  console.log(`Using account: ${accounts[0]}`);
}

// ═══════════════════════════════════════════════════════════════
//  Voter Database (Fingerprint ID based, persisted to JSON)
// ═══════════════════════════════════════════════════════════════
const VOTERS_FILE = path.resolve(__dirname, "voters.json");

function loadVoters() {
  try {
    if (fs.existsSync(VOTERS_FILE)) {
      const data = JSON.parse(fs.readFileSync(VOTERS_FILE, "utf8"));
      return data.voters || {};
    }
  } catch (err) {
    console.error("Error loading voters.json:", err.message);
  }
  return {};
}

function saveVoters(voters) {
  try {
    fs.writeFileSync(VOTERS_FILE, JSON.stringify({ voters }, null, 2));
  } catch (err) {
    console.error("Error saving voters.json:", err.message);
  }
}

let VOTERS = loadVoters();

// Track which voters have voted (in-memory, mirrors on-chain state)
const votedLocally = new Set();

// Track recently authenticated voters (fingerprint auth → vote window)
const recentlyAuthenticated = new Map(); // voterId → { timestamp, voterName }
const AUTH_WINDOW_MS = 60 * 1000; // 60 seconds to complete voting after fingerprint auth

// ═══════════════════════════════════════════════════════════════
//  Vote Transaction Log (real blockchain data)
// ═══════════════════════════════════════════════════════════════
let voteLog = [];
const MAX_VOTE_LOG = 200;

// ═══════════════════════════════════════════════════════════════
//  AI Anomaly Detection Engine
// ═══════════════════════════════════════════════════════════════
const voteTimestamps = [];          // Tracks timestamps of all votes
const voterVoteTimes = new Map();   // voterId → timestamp (for per-voter analysis)
const candidateVoteHistory = {};    // candidateId → [timestamps]
const anomalyLog = [];              // Detected anomalies
const MAX_ANOMALY_LOG = 50;

// Anomaly detection thresholds
const RAPID_VOTE_THRESHOLD_MS = 3000;     // Votes less than 3s apart = suspicious
const BURST_WINDOW_MS = 30000;            // 30-second window for burst detection
const BURST_COUNT_THRESHOLD = 5;          // 5+ votes in 30s = burst
const SKEW_THRESHOLD = 0.70;              // If one candidate has 70%+ of votes = skewed
const MIN_VOTES_FOR_ANALYSIS = 3;         // Need at least 3 votes before analyzing
const UNIFORM_INTERVAL_TOLERANCE = 500;   // 500ms tolerance for "suspiciously uniform" intervals

function analyzeVoteAnomaly(voterId, candidateId, candidateName, voterName) {
  const now = Date.now();
  
  // ── 1. Rapid-Fire Detection ──
  if (voteTimestamps.length > 0) {
    const lastVoteTime = voteTimestamps[voteTimestamps.length - 1];
    const gap = now - lastVoteTime;
    if (gap < RAPID_VOTE_THRESHOLD_MS) {
      addAnomaly({
        type: 'rapid_vote',
        severity: gap < 1000 ? 'high' : 'medium',
        title: 'Rapid Successive Vote',
        description: `Vote by "${voterName}" came only ${(gap / 1000).toFixed(1)}s after the previous vote. Normal human flow takes longer.`,
        voterId,
        candidateId,
        candidateName,
        metric: `${(gap / 1000).toFixed(1)}s gap`,
      });
    }
  }

  // Track this vote's timestamp
  voteTimestamps.push(now);
  voterVoteTimes.set(voterId, now);

  // Track per-candidate vote history
  if (!candidateVoteHistory[candidateId]) candidateVoteHistory[candidateId] = [];
  candidateVoteHistory[candidateId].push(now);

  // ── 2. Burst Detection (many votes in a short window) ──
  const recentVotes = voteTimestamps.filter(t => now - t < BURST_WINDOW_MS);
  if (recentVotes.length >= BURST_COUNT_THRESHOLD) {
    // Only report burst once per window (check if we already reported recently)
    const recentBurst = anomalyLog.find(a => 
      a.type === 'vote_burst' && now - new Date(a.timestamp).getTime() < BURST_WINDOW_MS
    );
    if (!recentBurst) {
      addAnomaly({
        type: 'vote_burst',
        severity: recentVotes.length >= BURST_COUNT_THRESHOLD * 2 ? 'high' : 'medium',
        title: 'Vote Burst Detected',
        description: `${recentVotes.length} votes recorded in the last ${BURST_WINDOW_MS / 1000}s. This is unusually high activity.`,
        metric: `${recentVotes.length} votes in ${BURST_WINDOW_MS / 1000}s`,
      });
    }
  }

  // ── 3. Distribution Skew Detection ──
  if (voteTimestamps.length >= MIN_VOTES_FOR_ANALYSIS) {
    const totalVotes = voteTimestamps.length;
    for (const [cId, times] of Object.entries(candidateVoteHistory)) {
      const ratio = times.length / totalVotes;
      if (ratio >= SKEW_THRESHOLD && totalVotes >= 4) {
        // Only report if not already reported for this threshold crossing
        const alreadyReported = anomalyLog.find(a =>
          a.type === 'distribution_skew' && a.candidateId == cId && 
          Math.abs(a.ratio - ratio) < 0.05
        );
        if (!alreadyReported) {
          // Use the passed candidateName if this is the candidate we just voted for,
          // otherwise look it up from the vote log
          const cName = (parseInt(cId) === candidateId) ? candidateName : getCandidateNameById(cId);
          addAnomaly({
            type: 'distribution_skew',
            severity: ratio >= 0.9 ? 'high' : 'medium',
            title: 'Vote Distribution Anomaly',
            description: `Candidate "${cName}" has ${(ratio * 100).toFixed(0)}% of all votes (${times.length}/${totalVotes}). Statistically unusual distribution.`,
            candidateId: parseInt(cId),
            metric: `${(ratio * 100).toFixed(0)}% share`,
            ratio,
          });
        }
      }
    }
  }

  // ── 4. Uniform Interval Detection (bot-like behavior) ──
  if (voteTimestamps.length >= 4) {
    const recent = voteTimestamps.slice(-5);
    const intervals = [];
    for (let i = 1; i < recent.length; i++) {
      intervals.push(recent[i] - recent[i - 1]);
    }
    if (intervals.length >= 3) {
      const avgInterval = intervals.reduce((a, b) => a + b, 0) / intervals.length;
      const allUniform = intervals.every(iv => Math.abs(iv - avgInterval) < UNIFORM_INTERVAL_TOLERANCE);
      if (allUniform && avgInterval < 10000) {
        const alreadyReported = anomalyLog.find(a =>
          a.type === 'uniform_interval' && now - new Date(a.timestamp).getTime() < 60000
        );
        if (!alreadyReported) {
          addAnomaly({
            type: 'uniform_interval',
            severity: 'high',
            title: 'Suspiciously Uniform Timing',
            description: `Last ${intervals.length + 1} votes arrived at nearly identical intervals (~${(avgInterval / 1000).toFixed(1)}s apart). This pattern resembles automated voting.`,
            metric: `~${(avgInterval / 1000).toFixed(1)}s intervals`,
          });
        }
      }
    }
  }
}

function getCandidateNameById(id) {
  // Fallback — real name comes from the smart contract at vote time
  for (const entry of voteLog) {
    if (entry.candidateId == id) return entry.candidateName;
  }
  return `Candidate #${id}`;
}

function addAnomaly(anomaly) {
  anomaly.id = `anomaly_${Date.now()}_${Math.random().toString(36).substr(2, 6)}`;
  anomaly.timestamp = new Date().toISOString();
  anomaly.dismissed = false;
  anomalyLog.push(anomaly);
  
  // Cap the log
  if (anomalyLog.length > MAX_ANOMALY_LOG) {
    anomalyLog.splice(0, anomalyLog.length - MAX_ANOMALY_LOG);
  }
  
  console.log(`🤖 AI ANOMALY [${anomaly.severity.toUpperCase()}]: ${anomaly.title} — ${anomaly.description}`);
}

function resetAnomalyEngine() {
  voteTimestamps.length = 0;
  voterVoteTimes.clear();
  for (const key in candidateVoteHistory) delete candidateVoteHistory[key];
  anomalyLog.length = 0;
  console.log('🤖 AI Anomaly engine reset');
}

// ═══════════════════════════════════════════════════════════════
//  Admin Session Management (with token expiration)
// ═══════════════════════════════════════════════════════════════
const TOKEN_EXPIRY_MS = 24 * 60 * 60 * 1000; // 24 hours
const adminTokens = new Map(); // token -> { createdAt }

function generateToken() {
  return crypto.randomBytes(32).toString("hex");
}

function requireAdmin(req, res, next) {
  const authHeader = req.headers.authorization;
  if (!authHeader || !authHeader.startsWith("Bearer ")) {
    return res.status(401).json({ success: false, error: "Authentication required" });
  }
  const token = authHeader.split(" ")[1];
  const tokenData = adminTokens.get(token);
  if (!tokenData) {
    return res.status(401).json({ success: false, error: "Invalid or expired token" });
  }
  // Check expiration
  if (Date.now() - tokenData.createdAt > TOKEN_EXPIRY_MS) {
    adminTokens.delete(token);
    return res.status(401).json({ success: false, error: "Token expired. Please login again." });
  }
  next();
}

// Device secret validation for vote endpoint
function requireDeviceSecret(req, res, next) {
  const secret = req.headers["x-device-secret"];
  if (secret !== DEVICE_SECRET) {
    return res.status(401).json({ success: false, error: "Unauthorized: Invalid device secret" });
  }
  next();
}

// Accept either admin token OR device secret (for ESP32-originated admin actions)
function requireAdminOrDevice(req, res, next) {
  // Check device secret first (ESP32)
  const secret = req.headers["x-device-secret"];
  if (secret === DEVICE_SECRET) {
    return next();
  }
  // Fall back to admin token (browser)
  requireAdmin(req, res, next);
}

// ═══════════════════════════════════════════════════════════════
//  Device Heartbeat (ESP32 → Server → Dashboard)
// ═══════════════════════════════════════════════════════════════
let deviceStatus = {
  connected: false,
  lastHeartbeat: null,
  wifiRSSI: null,
  freeHeap: null,
  fingerprint: {
    connected: false,
    templateCount: 0,
    capacity: 0,
  },
  currentScreen: "",
  uptime: 0,
};

// ═══════════════════════════════════════════════════════════════
//  Enrollment Queue (browser → server → ESP32)
// ═══════════════════════════════════════════════════════════════
let enrollmentQueue = [];
let enrollmentIdCounter = 1;
const MAX_ENROLLMENT_QUEUE = 100;
const ENROLLMENT_PRUNE_AGE_MS = 60 * 60 * 1000; // 1 hour

function pruneEnrollmentQueue() {
  const now = Date.now();
  enrollmentQueue = enrollmentQueue.filter((e) => {
    // Keep active enrollments (pending/enrolling)
    if (e.status === "pending" || e.status === "enrolling") return true;
    // Keep recent completed/failed/cancelled entries
    if (e.completedAt) {
      return now - new Date(e.completedAt).getTime() < ENROLLMENT_PRUNE_AGE_MS;
    }
    return true;
  });
  // Hard cap
  if (enrollmentQueue.length > MAX_ENROLLMENT_QUEUE) {
    enrollmentQueue = enrollmentQueue.slice(-MAX_ENROLLMENT_QUEUE);
  }
}

// ═══════════════════════════════════════════════════════════════
//  Express App
// ═══════════════════════════════════════════════════════════════
const app = express();
app.use(cors());
app.use(express.json());

// Serve the browser UI from public/
app.use(express.static(path.join(__dirname, "public")));

// ─── Health Check ───────────────────────────────────────────────
app.get("/api/health", (req, res) => {
  res.json({
    status: "ok",
    message: "Blockchain Voting System API (Fingerprint Auth)",
    contractAddress: CONTRACT_ADDRESS,
    ganacheUrl: GANACHE_URL,
    endpoints: [
      "/api/admin/login",
      "/api/auth/fingerprint",
      "/api/register",
      "/api/voters",
      "/api/candidates",
      "/api/vote",
      "/api/results",
      "/api/votes/log",
      "/api/admin/enroll",
      "/api/enroll/pending",
      "/api/enroll/complete",
      "/api/heartbeat",
      "/api/device/status",
      "/api/blockchain/status",
    ],
  });
});

// ─── Blockchain Status ──────────────────────────────────────────
// Dashboard polls this to show Ganache connection status
app.get("/api/blockchain/status", async (req, res) => {
  try {
    const blockNumber = await provider.getBlockNumber();
    const network = await provider.getNetwork();
    return res.json({
      success: true,
      connected: true,
      blockNumber,
      networkId: network.chainId,
      contractAddress: CONTRACT_ADDRESS,
      ganacheUrl: GANACHE_URL,
    });
  } catch (err) {
    return res.json({
      success: true,
      connected: false,
      error: err.message,
      contractAddress: CONTRACT_ADDRESS,
      ganacheUrl: GANACHE_URL,
    });
  }
});

// ═══════════════════════════════════════════════════════════════
//  Device Heartbeat Endpoints
// ═══════════════════════════════════════════════════════════════

// ─── POST /api/heartbeat ──────────────────────────────────────
// ESP32 sends this every 5 seconds with its status
app.post("/api/heartbeat", (req, res) => {
  const { wifiRSSI, freeHeap, fingerprint, currentScreen, uptime } = req.body;

  deviceStatus.connected = true;
  deviceStatus.lastHeartbeat = new Date().toISOString();
  deviceStatus.wifiRSSI = wifiRSSI || null;
  deviceStatus.freeHeap = freeHeap || null;
  deviceStatus.currentScreen = currentScreen || "";
  deviceStatus.uptime = uptime || 0;

  if (fingerprint) {
    deviceStatus.fingerprint.connected = fingerprint.connected || false;
    deviceStatus.fingerprint.templateCount = fingerprint.templateCount || 0;
    deviceStatus.fingerprint.capacity = fingerprint.capacity || 0;
  }

  return res.json({ success: true });
});

// ─── GET /api/device/status ───────────────────────────────────
// Dashboard polls this to show hardware indicators
app.get("/api/device/status", (req, res) => {
  // If last heartbeat was more than 10 seconds ago, mark as disconnected
  if (deviceStatus.lastHeartbeat) {
    const elapsed = Date.now() - new Date(deviceStatus.lastHeartbeat).getTime();
    if (elapsed > 10000) {
      deviceStatus.connected = false;
    }
  }

  return res.json({
    success: true,
    device: deviceStatus,
  });
});

// ═══════════════════════════════════════════════════════════════
//  Admin Authentication
// ═══════════════════════════════════════════════════════════════

// ─── POST /api/admin/login ─────────────────────────────────────
app.post("/api/admin/login", (req, res) => {
  const { username, password } = req.body;

  if (!username || !password) {
    return res.status(400).json({ success: false, error: "Username and password are required" });
  }

  if (username.toLowerCase() !== ADMIN_USERNAME.toLowerCase() || password !== ADMIN_PASSWORD) {
    return res.status(401).json({ success: false, error: "Invalid credentials" });
  }

  const token = generateToken();
  adminTokens.set(token, { createdAt: Date.now() });

  console.log(`Admin '${username}' logged in`);

  return res.json({
    success: true,
    token,
    admin: { username: ADMIN_USERNAME, name: "Saurabh" },
    message: "Admin login successful",
  });
});

// ─── POST /api/admin/logout ────────────────────────────────────
app.post("/api/admin/logout", requireAdmin, (req, res) => {
  const token = req.headers.authorization.split(" ")[1];
  adminTokens.delete(token);
  return res.json({ success: true, message: "Logged out" });
});

// ─── GET /api/admin/verify ─────────────────────────────────────
app.get("/api/admin/verify", requireAdmin, (req, res) => {
  return res.json({ success: true, admin: { username: ADMIN_USERNAME, name: "Saurabh" } });
});

// ═══════════════════════════════════════════════════════════════
//  Enrollment Queue (Admin triggers from browser, ESP32 executes)
// ═══════════════════════════════════════════════════════════════

// ─── POST /api/admin/enroll ────────────────────────────────────
// Admin submits a new voter for enrollment (from browser)
app.post("/api/admin/enroll", requireAdmin, (req, res) => {
  const { name, userId } = req.body;

  if (!name || !userId) {
    return res.status(400).json({ success: false, error: "name and userId are required" });
  }

  // Check if there's already an active enrollment
  const active = enrollmentQueue.find(e => e.status === "pending" || e.status === "enrolling");
  if (active) {
    return res.status(409).json({
      success: false,
      error: "Another enrollment is already in progress",
      activeEnrollment: active,
    });
  }

  // Prune old entries before adding new ones
  pruneEnrollmentQueue();

  const enrollment = {
    id: enrollmentIdCounter++,
    name: name.trim(),
    userId: userId.trim(),
    status: "pending", // pending → enrolling → completed / failed
    fingerprintId: null,
    createdAt: new Date().toISOString(),
    completedAt: null,
    error: null,
  };

  enrollmentQueue.push(enrollment);
  console.log(`Enrollment queued: ${enrollment.name} (ID: ${enrollment.userId})`);

  return res.json({
    success: true,
    enrollment,
    message: "Enrollment request queued. Ask voter to place finger on sensor.",
  });
});

// ─── GET /api/admin/enroll/:id/status ──────────────────────────
// Browser polls this to check enrollment progress
app.get("/api/admin/enroll/:id/status", requireAdmin, (req, res) => {
  const id = parseInt(req.params.id);
  const enrollment = enrollmentQueue.find(e => e.id === id);

  if (!enrollment) {
    return res.status(404).json({ success: false, error: "Enrollment not found" });
  }

  return res.json({ success: true, enrollment });
});

// ─── DELETE /api/admin/enroll/:id ──────────────────────────────
// Cancel a pending enrollment
app.delete("/api/admin/enroll/:id", requireAdmin, (req, res) => {
  const id = parseInt(req.params.id);
  const idx = enrollmentQueue.findIndex(e => e.id === id);

  if (idx === -1) {
    return res.status(404).json({ success: false, error: "Enrollment not found" });
  }

  enrollmentQueue[idx].status = "cancelled";
  console.log(`Enrollment cancelled: ${enrollmentQueue[idx].name}`);

  return res.json({ success: true, message: "Enrollment cancelled" });
});

// ─── GET /api/enroll/pending ───────────────────────────────────
// ESP32 polls this endpoint to check for pending enrollments
app.get("/api/enroll/pending", (req, res) => {
  const pending = enrollmentQueue.find(e => e.status === "pending");

  if (!pending) {
    return res.json({ success: true, hasPending: false });
  }

  // Mark as "enrolling" so it won't be picked up again
  pending.status = "enrolling";
  console.log(`ESP32 picked up enrollment: ${pending.name}`);

  return res.json({
    success: true,
    hasPending: true,
    enrollment: {
      id: pending.id,
      name: pending.name,
      userId: pending.userId,
    },
  });
});

// ─── POST /api/enroll/complete ─────────────────────────────────
// ESP32 calls this after fingerprint enrollment is done
app.post("/api/enroll/complete", (req, res) => {
  const { enrollmentId, fingerprintId, success: wasSuccessful, error: errorMsg } = req.body;

  if (enrollmentId === undefined || enrollmentId === null) {
    return res.status(400).json({ success: false, error: "enrollmentId is required" });
  }

  const enrollment = enrollmentQueue.find(e => e.id === enrollmentId);
  if (!enrollment) {
    return res.status(404).json({ success: false, error: "Enrollment not found" });
  }

  if (wasSuccessful && fingerprintId) {
    // Register the voter
    const voterId = `fp_${fingerprintId}`;

    // Check if fingerprint already used
    if (VOTERS[voterId]) {
      enrollment.status = "failed";
      enrollment.error = `Fingerprint ID ${fingerprintId} already registered to ${VOTERS[voterId].name}`;
      enrollment.completedAt = new Date().toISOString();
      return res.json({ success: false, error: enrollment.error });
    }

    VOTERS[voterId] = { name: enrollment.name, fingerprintId: parseInt(fingerprintId) };
    saveVoters(VOTERS);

    enrollment.status = "completed";
    enrollment.fingerprintId = parseInt(fingerprintId);
    enrollment.completedAt = new Date().toISOString();

    console.log(`Enrollment completed: ${enrollment.name} → FP#${fingerprintId}`);

    return res.json({
      success: true,
      message: `Voter "${enrollment.name}" registered with fingerprint ${fingerprintId}`,
      voter: { voterId, name: enrollment.name, fingerprintId: parseInt(fingerprintId) },
    });
  } else {
    enrollment.status = "failed";
    enrollment.error = errorMsg || "Enrollment failed on device";
    enrollment.completedAt = new Date().toISOString();

    console.log(`Enrollment failed: ${enrollment.name} — ${enrollment.error}`);

    return res.json({ success: false, error: enrollment.error });
  }
});

// ═══════════════════════════════════════════════════════════════
//  Existing Endpoints (fingerprint auth, voting, etc.)
// ═══════════════════════════════════════════════════════════════

// ─── POST /api/auth/fingerprint ─────────────────────────────────
// ESP32 sends the fingerprint ID after a successful scan
app.post("/api/auth/fingerprint", async (req, res) => {
  const { fingerprintId } = req.body;

  if (fingerprintId === undefined || fingerprintId === null) {
    return res.status(400).json({ success: false, error: "fingerprintId is required" });
  }

  const voterId = `fp_${fingerprintId}`;
  const voter = VOTERS[voterId];

  if (!voter) {
    return res.status(404).json({
      success: false,
      error: "Fingerprint not registered. Please register first.",
    });
  }

  // Check blockchain state (survives server restarts)
  try {
    const alreadyVotedOnChain = await votingContract.hasVoted(voterId);
    if (alreadyVotedOnChain) {
      votedLocally.add(voterId);
      return res.status(403).json({
        success: false,
        error: "You have already voted",
        alreadyVoted: true,
        voter: { voterId, name: voter.name },
      });
    }
  } catch (err) {
    console.error("Error checking blockchain vote status:", err.message);
    if (votedLocally.has(voterId)) {
      return res.status(403).json({
        success: false,
        error: "You have already voted",
        alreadyVoted: true,
        voter: { voterId, name: voter.name },
      });
    }
  }

  // Track this authentication for vote authorization
  recentlyAuthenticated.set(voterId, { timestamp: Date.now(), name: voter.name });

  return res.json({
    success: true,
    voter: { voterId, name: voter.name, fingerprintId: voter.fingerprintId },
    message: "Authentication successful",
  });
});

// ─── POST /api/login (kept for web dashboard compatibility) ─────
app.post("/api/login", async (req, res) => {
  const { voterId } = req.body;

  if (!voterId) {
    return res.status(400).json({ success: false, error: "voterId is required" });
  }

  const voter = VOTERS[voterId];
  if (!voter) {
    return res.status(401).json({ success: false, error: "Voter not found" });
  }

  // Check blockchain state
  try {
    const alreadyVotedOnChain = await votingContract.hasVoted(voterId);
    if (alreadyVotedOnChain) {
      votedLocally.add(voterId);
      return res.status(403).json({ success: false, error: "You have already voted", alreadyVoted: true });
    }
  } catch (err) {
    console.error("Error checking blockchain vote status:", err.message);
    if (votedLocally.has(voterId)) {
      return res.status(403).json({ success: false, error: "You have already voted", alreadyVoted: true });
    }
  }

  return res.json({
    success: true,
    voter: { voterId, name: voter.name },
    message: "Login successful",
  });
});

// ─── POST /api/register ────────────────────────────────────────
// Register a new voter with a fingerprint ID (admin only)
app.post("/api/register", requireAdminOrDevice, (req, res) => {
  const { fingerprintId, name } = req.body;

  if (!fingerprintId || !name) {
    return res.status(400).json({ success: false, error: "fingerprintId and name are required" });
  }

  const voterId = `fp_${fingerprintId}`;

  // Check if this fingerprint ID is already registered
  if (VOTERS[voterId]) {
    return res.status(409).json({
      success: false,
      error: `Fingerprint ID ${fingerprintId} is already registered to ${VOTERS[voterId].name}`,
    });
  }

  // Register the voter
  VOTERS[voterId] = { name: name.trim(), fingerprintId: parseInt(fingerprintId) };
  saveVoters(VOTERS);

  console.log(`Registered voter: ${name} (fingerprint ID: ${fingerprintId})`);

  return res.json({
    success: true,
    message: `Voter "${name}" registered successfully`,
    voter: { voterId, name: name.trim(), fingerprintId: parseInt(fingerprintId) },
  });
});

// ─── DELETE /api/register/:voterId ──────────────────────────────
// Delete a registered voter (admin only, syncs with blockchain)
app.delete("/api/register/:voterId", requireAdmin, async (req, res) => {
  const { voterId } = req.params;

  if (!VOTERS[voterId]) {
    return res.status(404).json({ success: false, error: "Voter not found" });
  }

  const name = VOTERS[voterId].name;
  delete VOTERS[voterId];
  saveVoters(VOTERS);

  // Sync with blockchain: clear hasVoted flag so this fingerprint slot can be reused
  try {
    const tx = await votingContract.resetVoter(voterId);
    await tx.wait();
    console.log(`Blockchain: cleared hasVoted for ${voterId}`);
  } catch (err) {
    console.error(`Blockchain resetVoter failed for ${voterId}:`, err.message);
    // Continue anyway — the voter is deleted from local DB
  }

  // Clear from local voted set
  votedLocally.delete(voterId);

  console.log(`Deleted voter: ${name} (${voterId})`);

  return res.json({ success: true, message: `Voter "${name}" deleted` });
});

// ─── POST /api/admin/reset-voters ──────────────────────────────
// Reset all voters — clears voters.json AND blockchain state (admin only)
app.post("/api/admin/reset-voters", requireAdminOrDevice, async (req, res) => {
  const count = Object.keys(VOTERS).length;
  VOTERS = {};
  saveVoters(VOTERS);

  // Clear local voted set
  votedLocally.clear();

  // Reset AI anomaly engine
  resetAnomalyEngine();

  // Clear vote log
  voteLog = [];

  // Sync with blockchain: reset the entire election
  try {
    const tx = await votingContract.resetElection();
    await tx.wait();
    console.log(`Blockchain: election reset (all votes cleared)`);
  } catch (err) {
    console.error("Blockchain resetElection failed:", err.message);
  }

  console.log(`[ADMIN RESET] Cleared ${count} voters from database (election reset).`);
  return res.json({ success: true, message: `Cleared ${count} voters and reset election`, count });
});

// ─── GET /api/voters ────────────────────────────────────────────
// List all registered voters (parallelized blockchain calls)
app.get("/api/voters", async (req, res) => {
  const voterEntries = Object.entries(VOTERS);

  // Parallel blockchain queries for vote status
  const voterList = await Promise.all(
    voterEntries.map(async ([voterId, voter]) => {
      let hasVoted = votedLocally.has(voterId);

      if (!hasVoted) {
        try {
          hasVoted = await votingContract.hasVoted(voterId);
          if (hasVoted) votedLocally.add(voterId);
        } catch (err) {
          // ignore
        }
      }

      return {
        voterId,
        name: voter.name,
        fingerprintId: voter.fingerprintId,
        hasVoted,
      };
    })
  );

  return res.json({ success: true, voters: voterList });
});

// ─── GET /api/candidates ───────────────────────────────────────
app.get("/api/candidates", async (req, res) => {
  try {
    const count = await votingContract.getCandidateCount();
    const candidates = [];
    let votingStarted = false;

    try {
      votingStarted = await votingContract.votingStarted();
    } catch (e) { /* Old contract without votingStarted */ }

    for (let i = 0; i < count.toNumber(); i++) {
      const [name, voteCount] = await votingContract.getCandidate(i);
      let active = true;
      try {
        active = await votingContract.isCandidateActive(i);
      } catch (e) { /* Old contract without active flag */ }
      if (active) {
        candidates.push({ id: i, name, voteCount: voteCount.toNumber() });
      }
    }

    return res.json({ success: true, candidates, votingStarted });
  } catch (err) {
    console.error("Error fetching candidates:", err.message);
    return res.status(500).json({ success: false, error: "Failed to fetch candidates" });
  }
});

// ─── POST /api/candidates ── Add a new candidate ──────────────
app.post("/api/candidates", async (req, res) => {
  const token = req.headers.authorization?.replace("Bearer ", "");
  if (!token || !adminSessions.has(token)) {
    return res.status(401).json({ success: false, error: "Unauthorized" });
  }

  const { name } = req.body;
  if (!name || !name.trim()) {
    return res.status(400).json({ success: false, error: "Candidate name is required" });
  }

  try {
    const tx = await votingContract.addCandidate(name.trim());
    await tx.wait();
    console.log(`Candidate added: ${name.trim()}`);
    return res.json({ success: true, message: `Candidate '${name.trim()}' added` });
  } catch (err) {
    if (err.message.includes("Cannot modify candidates after voting")) {
      return res.status(403).json({ success: false, error: "Voting has started — candidates are locked" });
    }
    console.error("Error adding candidate:", err.message);
    return res.status(500).json({ success: false, error: "Failed to add candidate" });
  }
});

// ─── PUT /api/candidates/:id ── Update candidate name ─────────
app.put("/api/candidates/:id", async (req, res) => {
  const token = req.headers.authorization?.replace("Bearer ", "");
  if (!token || !adminSessions.has(token)) {
    return res.status(401).json({ success: false, error: "Unauthorized" });
  }

  const candidateId = parseInt(req.params.id);
  const { name } = req.body;
  if (!name || !name.trim()) {
    return res.status(400).json({ success: false, error: "New name is required" });
  }

  try {
    const tx = await votingContract.updateCandidate(candidateId, name.trim());
    await tx.wait();
    console.log(`Candidate ${candidateId} renamed to: ${name.trim()}`);
    return res.json({ success: true, message: `Candidate updated to '${name.trim()}'` });
  } catch (err) {
    if (err.message.includes("Cannot modify candidates after voting")) {
      return res.status(403).json({ success: false, error: "Voting has started — candidates are locked" });
    }
    console.error("Error updating candidate:", err.message);
    return res.status(500).json({ success: false, error: "Failed to update candidate" });
  }
});

// ─── DELETE /api/candidates/:id ── Remove a candidate ─────────
app.delete("/api/candidates/:id", async (req, res) => {
  const token = req.headers.authorization?.replace("Bearer ", "");
  if (!token || !adminSessions.has(token)) {
    return res.status(401).json({ success: false, error: "Unauthorized" });
  }

  const candidateId = parseInt(req.params.id);

  try {
    const tx = await votingContract.removeCandidate(candidateId);
    await tx.wait();
    console.log(`Candidate ${candidateId} removed`);
    return res.json({ success: true, message: "Candidate removed" });
  } catch (err) {
    if (err.message.includes("Cannot modify candidates after voting")) {
      return res.status(403).json({ success: false, error: "Voting has started — candidates are locked" });
    }
    console.error("Error removing candidate:", err.message);
    return res.status(500).json({ success: false, error: "Failed to remove candidate" });
  }
});

// ─── POST /api/vote ─────────────────────────────────────────────
// Cast a vote — requires device secret from ESP32
app.post("/api/vote", async (req, res) => {
  const { voterId, candidateId } = req.body;

  if (voterId === undefined || candidateId === undefined) {
    return res.status(400).json({ success: false, error: "voterId and candidateId are required" });
  }

  // Authorize: must have device secret OR recent fingerprint authentication
  const hasDeviceSecret = req.headers["x-device-secret"] === DEVICE_SECRET;
  const authEntry = recentlyAuthenticated.get(voterId);
  const isRecentlyAuthed = authEntry && (Date.now() - authEntry.timestamp < AUTH_WINDOW_MS);

  if (!hasDeviceSecret && !isRecentlyAuthed) {
    return res.status(401).json({ 
      success: false, 
      error: "Unauthorized: Fingerprint authentication required before voting" 
    });
  }

  // Clear the auth entry to prevent reuse
  if (isRecentlyAuthed) {
    recentlyAuthenticated.delete(voterId);
  }

  // Verify voter exists
  if (!VOTERS[voterId]) {
    return res.status(401).json({ success: false, error: "Unknown voter" });
  }

  // Check local voted set
  if (votedLocally.has(voterId)) {
    return res.status(403).json({ success: false, error: "You have already voted", alreadyVoted: true });
  }

  try {
    console.log(`Vote received: voter=${voterId}, candidate=${candidateId}`);

    // Send transaction to blockchain
    const tx = await votingContract.vote(candidateId, voterId);
    console.log(`Transaction sent: ${tx.hash}`);
    const receipt = await tx.wait();
    console.log(`Transaction confirmed in block ${receipt.blockNumber}`);

    // Mark as voted locally
    votedLocally.add(voterId);

    // Fetch updated results for this candidate
    const [name, voteCount] = await votingContract.getCandidate(candidateId);

    // Record in vote log with REAL blockchain data
    const voterName = VOTERS[voterId] ? VOTERS[voterId].name : "Unknown";

    // 🤖 AI: Analyze this vote for anomalies
    analyzeVoteAnomaly(voterId, candidateId, name, voterName);

    voteLog.push({
      voter: voterId,
      voterName: voterName,
      candidateId: candidateId,
      candidateName: name,
      transactionHash: tx.hash,
      blockNumber: receipt.blockNumber,
      timestamp: new Date().toISOString(),
    });

    // Cap log size
    if (voteLog.length > MAX_VOTE_LOG) {
      voteLog = voteLog.slice(-MAX_VOTE_LOG);
    }

    return res.json({
      success: true,
      message: "Vote recorded on blockchain!",
      transactionHash: tx.hash,
      blockNumber: receipt.blockNumber,
      candidate: { id: candidateId, name, voteCount: voteCount.toNumber() },
    });
  } catch (err) {
    console.error("Voting error:", err.message);

    // If the smart contract rejected it (already voted on-chain)
    if (err.message.includes("already voted")) {
      votedLocally.add(voterId);
      return res.status(403).json({ success: false, error: "Voter has already voted (on-chain)", alreadyVoted: true });
    }

    return res.status(500).json({ success: false, error: "Transaction failed: " + err.message });
  }
});

// ─── GET /api/votes/log ────────────────────────────────────────
// Returns real blockchain transaction log for the dashboard
app.get("/api/votes/log", (req, res) => {
  return res.json({
    success: true,
    votes: voteLog,
    count: voteLog.length,
  });
});

// ─── GET /api/results ──────────────────────────────────────────
app.get("/api/results", async (req, res) => {
  try {
    const count = await votingContract.getCandidateCount();
    const candidates = [];
    let totalVotes = 0;

    for (let i = 0; i < count.toNumber(); i++) {
      const [name, voteCount] = await votingContract.getCandidate(i);
      const votes = voteCount.toNumber();
      candidates.push({ id: i, name, voteCount: votes });
      totalVotes += votes;
    }

    return res.json({ success: true, totalVotes, candidates });
  } catch (err) {
    console.error("Error fetching results:", err.message);
    return res.status(500).json({ success: false, error: "Failed to fetch results" });
  }
});

// ═══════════════════════════════════════════════════════════════
//  AI Anomaly Detection Endpoint
// ═══════════════════════════════════════════════════════════════

// ─── GET /api/ai/anomalies ─────────────────────────────────────
// Returns detected anomalies for the admin dashboard
app.get("/api/ai/anomalies", (req, res) => {
  const activeAnomalies = anomalyLog.filter(a => !a.dismissed);
  const highCount = activeAnomalies.filter(a => a.severity === 'high').length;
  const mediumCount = activeAnomalies.filter(a => a.severity === 'medium').length;
  const lowCount = activeAnomalies.filter(a => a.severity === 'low').length;

  return res.json({
    success: true,
    anomalies: anomalyLog.slice().reverse(),  // newest first
    summary: {
      total: anomalyLog.length,
      active: activeAnomalies.length,
      high: highCount,
      medium: mediumCount,
      low: lowCount,
    },
    engine: {
      totalVotesTracked: voteTimestamps.length,
      status: 'active',
    },
  });
});

// ─── POST /api/ai/anomalies/:id/dismiss ────────────────────────
// Dismiss an anomaly alert (admin only)
app.post("/api/ai/anomalies/:id/dismiss", requireAdmin, (req, res) => {
  const { id } = req.params;
  const anomaly = anomalyLog.find(a => a.id === id);
  
  if (!anomaly) {
    return res.status(404).json({ success: false, error: "Anomaly not found" });
  }

  anomaly.dismissed = true;
  return res.json({ success: true, message: "Anomaly dismissed" });
});

// ═══════════════════════════════════════════════════════════════
//  Start Server
// ═══════════════════════════════════════════════════════════════
async function start() {
  await initContract();

  // Detect LAN IP for ESP32 connectivity
  const os = require("os");
  function getLanIP() {
    const interfaces = os.networkInterfaces();
    for (const name of Object.keys(interfaces)) {
      for (const iface of interfaces[name]) {
        if (iface.family === "IPv4" && !iface.internal) {
          return iface.address;
        }
      }
    }
    return "127.0.0.1";
  }

  app.listen(PORT, "0.0.0.0", () => {
    const lanIP = getLanIP();
    console.log("==============================================");
    console.log("  Blockchain Voting System - Backend");
    console.log("  🔐 Fingerprint Authentication Enabled");
    console.log("  👤 Admin Panel: Browser-based");
    console.log(`  Server:   http://localhost:${PORT}`);
    console.log(`  LAN:      http://${lanIP}:${PORT}  ← Use this IP in ESP32 firmware`);
    console.log(`  Ganache:  ${GANACHE_URL}`);
    console.log(`  Contract: ${CONTRACT_ADDRESS}`);
    console.log(`  Admin:    ${ADMIN_USERNAME} / ***`);
    console.log("==============================================");
    console.log("\nEndpoints:");
    console.log("  POST /api/admin/login        - Admin login");
    console.log("  POST /api/admin/logout       - Admin logout");
    console.log("  GET  /api/admin/verify       - Verify admin token");
    console.log("  POST /api/admin/enroll       - Queue fingerprint enrollment");
    console.log("  GET  /api/admin/enroll/:id    - Check enrollment status");
    console.log("  GET  /api/enroll/pending     - ESP32 polls for enrollments");
    console.log("  POST /api/enroll/complete    - ESP32 reports enrollment done");
    console.log("  POST /api/auth/fingerprint   - Authenticate via fingerprint");
    console.log("  POST /api/register           - Register a new voter (admin)");
    console.log("  DELETE /api/register/:id     - Delete a voter (admin)");
    console.log("  GET  /api/voters             - List all registered voters");
    console.log("  GET  /api/candidates         - List candidates");
    console.log("  POST /api/vote               - Cast a vote (device auth)");
    console.log("  GET  /api/votes/log          - Vote transaction log");
    console.log("  GET  /api/results            - Get live results");
    console.log("  POST /api/heartbeat          - ESP32 heartbeat");
    console.log("  GET  /api/device/status      - Device status for dashboard\n");

    // Show registered voters on startup
    const voterCount = Object.keys(VOTERS).length;
    console.log(`  Registered voters: ${voterCount}`);
    for (const [id, voter] of Object.entries(VOTERS)) {
      console.log(`    ${id} → ${voter.name} (FP#${voter.fingerprintId})`);
    }
    console.log("");
  });
}

// Handle malformed JSON requests gracefully (must be after routes)
app.use((err, req, res, next) => {
  if (err.type === "entity.parse.failed") {
    return res.status(400).json({ success: false, error: "Invalid JSON in request body" });
  }
  next(err);
});

start().catch((err) => {
  console.error("Failed to start server:", err.message);
  process.exit(1);
});
