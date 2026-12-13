# 🗳️ Blockchain Voting System

> A secure, hardware-authenticated electronic voting system built with **ESP32 biometric hardware**, **Ethereum smart contracts**, and **AI-powered anomaly detection**.

[![Solidity](https://img.shields.io/badge/Solidity-0.8.17-363636?logo=solidity)](https://soliditylang.org/)
[![Node.js](https://img.shields.io/badge/Node.js-Express-339933?logo=node.js)](https://nodejs.org/)
[![ESP32](https://img.shields.io/badge/ESP32-Arduino-blue?logo=espressif)](https://www.espressif.com/)
[![Ethereum](https://img.shields.io/badge/Ethereum-Ganache-3C3C3D?logo=ethereum)](https://trufflesuite.com/ganache/)

---

## 📋 Table of Contents

- [Overview](#overview)
- [System Architecture](#system-architecture)
- [Voting Flow](#voting-flow)
- [Tech Stack](#tech-stack)
- [Hardware Requirements](#hardware-requirements)
- [Wiring Diagram](#wiring-diagram)
- [Software Prerequisites](#software-prerequisites)
- [Setup & Installation](#setup--installation)
- [Running the System](#running-the-system)
- [Admin Dashboard](#admin-dashboard)
- [API Reference](#api-reference)
- [AI Anomaly Detection](#ai-anomaly-detection)
- [Smart Contract](#smart-contract)
- [Project Structure](#project-structure)
- [Features](#features)
- [Oral Viva Q&A Guide](#oral-viva-qa-guide)
- [Limitations & Future Work](#limitations--future-work)
- [License](#license)

---

## Overview

This project implements a secure electronic voting system that combines **biometric fingerprint authentication** with **blockchain-based vote recording** to ensure:

- **One person, one vote** — enforced by fingerprint identity
- **Tamper-proof records** — votes stored on Ethereum blockchain (immutable)
- **Real-time monitoring** — admin dashboard with live results and AI anomaly alerts
- **Hardware security** — votes can only be cast through the physical ESP32 device
- **Transparency** — all votes verifiable on the blockchain with transaction hashes

The system consists of three layers:

| Layer | Component | Purpose |
|-------|-----------|---------|
| **Hardware** | ESP32 + Fingerprint Sensor + TFT Display | Voter authentication & vote input |
| **Middleware** | Node.js Express Server | Orchestration, enrollment, API gateway |
| **Blockchain** | Solidity Smart Contract on Ethereum | Immutable vote storage & counting |
| **Frontend** | Admin Dashboard (HTML/CSS/JS) | Real-time monitoring & management |

---

## System Architecture

```
┌──────────────────────────────────────────────────────────────────┐
│                    SYSTEM ARCHITECTURE                           │
├──────────────────────────────────────────────────────────────────┤
│                                                                  │
│   ┌──────────────────┐          ┌──────────────────┐            │
│   │  👆 R307 Sensor   │          │  📺 ILI9341 TFT  │            │
│   │  (Fingerprint)   │          │  (Touch Display) │            │
│   └────────┬─────────┘          └────────┬─────────┘            │
│            │ UART                        │ SPI                   │
│            ▼                             ▼                       │
│   ┌──────────────────────────────────────────────┐              │
│   │              ⚡ ESP32 Microcontroller         │              │
│   │  • Fingerprint enrollment & verification     │              │
│   │  • Candidate display & selection             │              │
│   │  • Vote submission via WiFi                  │              │
│   └────────────────────┬─────────────────────────┘              │
│                        │ HTTP (WiFi)                             │
│                        ▼                                         │
│   ┌──────────────────────────────────────────────┐              │
│   │           🖥️ Node.js Express Server          │              │
│   │  • REST API gateway (:3000)                  │              │
│   │  • Voter registry (voters.json)              │              │
│   │  • 🤖 AI anomaly detection engine            │              │
│   │  • Admin authentication (JWT-like tokens)    │              │
│   └───────────┬───────────────────┬──────────────┘              │
│               │ ethers.js          │ HTTP                        │
│               ▼                    ▼                             │
│   ┌──────────────────┐  ┌──────────────────────┐               │
│   │  ⛓️ Voting.sol    │  │  📊 Admin Dashboard   │               │
│   │  Smart Contract  │  │  (Browser SPA)       │               │
│   │  on Ganache      │  │  Live results, voter │               │
│   │  (:7545)         │  │  mgmt, AI monitor    │               │
│   └──────────────────┘  └──────────────────────┘               │
└──────────────────────────────────────────────────────────────────┘
```

---

## Voting Flow

```
VOTER VOTING FLOW:
═══════════════════════════════════════════════════════════════

1. Voter places finger on R307 sensor
                    │
2. ESP32 captures & matches fingerprint (fingerFastSearch)
                    │
3. ESP32 → Server: POST /api/auth/fingerprint {fingerprintId}
                    │
4. Server → Blockchain: hasVoted(voterId)? → No
                    │
5. Server → ESP32: ✅ Auth OK {voterId, voterName, candidates[]}
                    │
6. ESP32 shows candidate list on TFT screen
                    │
7. Voter taps desired candidate on touchscreen
                    │
8. ESP32 → Server: POST /api/vote {voterId, candidateId}
                    │
9. Server → Blockchain: vote(candidateId, voterId) → tx hash
                    │
10. Server runs AI anomaly check on vote pattern
                    │
11. ESP32 shows "Vote Recorded! ✓" with tx hash on TFT
                    │
12. Dashboard auto-updates results in real-time (3s polling)
```

---

## Tech Stack

| Component | Technology | Version |
|-----------|-----------|---------|
| Microcontroller | ESP32 Dev Board (WROOM-32) | — |
| Display | ILI9341 320×240 TFT (SPI) | — |
| Touch Controller | XPT2046 | — |
| Fingerprint Sensor | R307 / AS608 (UART) | — |
| Backend Runtime | Node.js | 18+ |
| Web Framework | Express.js | 4.18.2 |
| Blockchain Library | ethers.js | 5.7.2 |
| Smart Contract | Solidity | 0.8.17 |
| Local Blockchain | Ganache | 2.7.x |
| Solidity Compiler | solc (Node.js) | — |
| Firmware Platform | Arduino (ESP32 Core) | — |
| Display Library | TFT_eSPI | — |
| Fingerprint Library | Adafruit_Fingerprint | — |
| JSON Parsing (ESP32) | ArduinoJson | 6+ |

---

## Hardware Requirements

| Component | Qty | Approx Cost (INR) | Notes |
|-----------|-----|----------|-------|
| ESP32 Dev Board (30-pin) | 1 | ₹350-500 | Any ESP32-WROOM-32 variant |
| ILI9341 2.4" TFT Display | 1 | ₹250-400 | 240×320, SPI, with XPT2046 touch |
| R307 Fingerprint Sensor | 1 | ₹400-600 | UART, 3.3V compatible (or AS608) |
| Breadboard + Jumper Wires | — | ₹100-200 | For prototyping |
| USB Cable (Micro-B) | 1 | ₹50 | For ESP32 power + programming |

**Total hardware cost: ~₹1,200 - ₹1,700**

---

## Wiring Diagram

### ILI9341 TFT Display (SPI)

| TFT Pin | ESP32 Pin | GPIO |
|---------|-----------|------|
| VCC | 3.3V | — |
| GND | GND | — |
| CS | D15 | GPIO 15 |
| RESET | D4 | GPIO 4 |
| DC (RS) | D2 | GPIO 2 |
| SDI (MOSI) | D23 | GPIO 23 |
| SCK | D18 | GPIO 18 |
| LED | 3.3V | — |
| SDO (MISO) | D19 | GPIO 19 |
| T_CS | D21 | GPIO 21 |
| T_IRQ | — | Not connected |

### R307 Fingerprint Sensor (UART)

| Sensor Pin | ESP32 Pin | GPIO |
|------------|-----------|------|
| VCC (Red) | 3.3V | — |
| GND (Black) | GND | — |
| TX (Green) | RX2 | GPIO 17 |
| RX (White) | TX2 | GPIO 16 |

```
┌─────────────────────────────────────────────┐
│                  ESP32 Dev Board            │
│                                             │
│  GPIO 23 (MOSI) ────── SDI (TFT)           │
│  GPIO 18 (SCK)  ────── SCK (TFT)           │
│  GPIO 19 (MISO) ────── SDO (TFT)           │
│  GPIO 15 (CS)   ────── CS  (TFT)           │
│  GPIO 2  (DC)   ────── DC  (TFT)           │
│  GPIO 4  (RST)  ────── RST (TFT)           │
│  GPIO 21 (T_CS) ────── T_CS (Touch)        │
│                                             │
│  GPIO 17 (RX2)  ────── TX  (Fingerprint)   │
│  GPIO 16 (TX2)  ────── RX  (Fingerprint)   │
│                                             │
│  3.3V ──────────────── VCC (TFT + FP)      │
│  GND  ──────────────── GND (TFT + FP)      │
└─────────────────────────────────────────────┘
```

> ⚠️ **Important:** The fingerprint sensor TX goes to ESP32 RX (GPIO 17), and sensor RX goes to ESP32 TX (GPIO 16). This is a cross-connection.

---

## Software Prerequisites

| Software | Purpose | Download |
|----------|---------|----------|
| **Node.js** (v18+) | Backend server | [nodejs.org](https://nodejs.org/) |
| **Ganache** | Local Ethereum blockchain | [trufflesuite.com/ganache](https://trufflesuite.com/ganache/) |
| **Arduino IDE** (2.x) | Firmware upload | [arduino.cc](https://www.arduino.cc/en/software) |
| **Git** | Version control | [git-scm.com](https://git-scm.com/) |

### Arduino Libraries (Install via Library Manager)

- `TFT_eSPI` — Display driver
- `ArduinoJson` (v6+) — JSON parsing
- `Adafruit Fingerprint Sensor Library` — R307/AS608 driver

---

## Setup & Installation

### Step 1: Clone the Repository

```bash
git clone https://github.com/saurabhkhetre/voting-system.git
cd voting-system
```

### Step 2: Install Dependencies

```bash
# Install blockchain dependencies
cd blockchain
npm install

# Install server dependencies
cd ../server
npm install
```

### Step 3: Start Ganache

1. Open **Ganache** desktop application
2. Click **Quickstart (Ethereum)** or load a saved workspace
3. Ensure it runs on **`http://127.0.0.1:7545`**
4. Note the first account address (auto-funded with 100 ETH)

> 💡 **Tip:** Click **Save** in Ganache to save your workspace. This keeps your deployed contracts and accounts across restarts.

### Step 4: Deploy the Smart Contract

```bash
cd blockchain
node deploy.js
```

This will:
- Compile `contracts/Voting.sol` using `solc`
- Deploy to Ganache at `http://127.0.0.1:7545`
- Add 4 default candidates (Rahul Sharma, Priya Patel, Amit Kumar, Sneha Desai)
- Auto-update `server/.env` with the new contract address

Expected output:
```
Compiling Voting.sol ...
Compilation successful!
Deploying from account: 0x7169...
Voting contract deployed at: 0xABCD...
Adding default candidates ...
   Added: Rahul Sharma
   Added: Priya Patel
   Added: Amit Kumar
   Added: Sneha Desai
```

### Step 5: Start the Backend Server

```bash
cd ../server
npm start
```

The server prints:
```
Server:   http://localhost:3000
LAN:      http://192.168.x.x:3000  ← Use this IP in ESP32 firmware
Ganache:  http://127.0.0.1:7545
Contract: 0xABCD...
Admin:    saurabh / ***
```

> 📌 Note the **LAN IP** — you need this for the ESP32 firmware.

### Step 6: Configure & Upload Firmware

1. Open `firmware/voting_system/voting_system.ino` in Arduino IDE

2. Update WiFi and server settings (top of file):
   ```cpp
   const char* WIFI_SSID     = "YourWiFiName";
   const char* WIFI_PASSWORD = "YourWiFiPassword";
   const char* SERVER_IP     = "192.168.x.x";  // LAN IP from Step 5
   const int   SERVER_PORT   = 3000;
   ```

3. Configure `TFT_eSPI` library — Edit `User_Setup.h` in the TFT_eSPI library folder:
   ```cpp
   #define ILI9341_DRIVER
   #define TFT_MISO 19
   #define TFT_MOSI 23
   #define TFT_SCLK 18
   #define TFT_CS   15
   #define TFT_DC    2
   #define TFT_RST   4
   #define TOUCH_CS 21
   ```

4. In Arduino IDE:
   - Select board: **ESP32 Dev Module**
   - Select the correct COM port
   - Click **Upload**

### Step 7: Access the Admin Dashboard

Open `http://localhost:3000` in your browser.

| Field | Default Value |
|-------|--------------|
| Username | `saurabh` |
| Password | `admin123` |

---

## Running the System

### Quick Start Checklist (Every Time)

```bash
# 1. Open Ganache (load your saved workspace)
#    Make sure RPC is on http://127.0.0.1:7545

# 2. If this is a fresh Ganache workspace, deploy the contract:
cd blockchain
node deploy.js

# 3. Start the server:
cd ../server
npm start

# 4. Power on ESP32 (USB) — it auto-connects to WiFi + Server

# 5. Open dashboard in browser:
#    http://localhost:3000
```

### Full System Status Check

- [ ] Ganache is running on port 7545
- [ ] Contract is deployed (check `server/.env` for `CONTRACT_ADDRESS`)
- [ ] Server is running on port 3000
- [ ] ESP32 is powered and connected to WiFi
- [ ] Dashboard shows **⛓ Block #X** (green) in navbar = blockchain connected
- [ ] Dashboard shows ESP32 as **Connected** in hardware status panel

---

## Admin Dashboard

The admin dashboard provides a comprehensive real-time view of the election:

### Dashboard Panels

| Panel | Description |
|-------|-------------|
| **Stats Row** | Total votes, candidates count, registered voters, contract address |
| **Live Voting Results** | Animated progress bars showing each candidate's votes (auto-refreshes every 3s) |
| **Registered Voters** | Table of all voters with fingerprint ID, vote status, and delete button |
| **Enroll New Voter** | Register new voters via browser → ESP32 fingerprint enrollment flow |
| **🏛️ Manage Candidates** | Add, edit, delete candidates (locked after voting starts) |
| **🤖 AI Anomaly Monitor** | Real-time anomaly detection with severity alerts |
| **Transaction Log** | Blockchain transaction hashes, block numbers, timestamps |
| **Hardware Status** | ESP32 connection, fingerprint sensor, WiFi signal strength, uptime |

### Navbar Indicators

| Indicator | Meaning |
|-----------|---------|
| 🟢 `⛓ Block #29` | Ganache blockchain is connected, current block number |
| 🔴 `⛓ Disconnected` | Ganache is down — start it! |
| 🟢 `Live • Auto-refresh` | Dashboard is actively polling for updates |

### Candidate Management Rules

- **Before voting starts** → Admin can freely add, edit, delete candidates (🔓 Editable)
- **After first vote is cast** → All candidate editing is locked (🔒 Locked)
- **Reset election** → Unlocks candidate editing again

---

## API Reference

### Authentication

| Method | Endpoint | Auth | Description |
|--------|----------|------|-------------|
| `POST` | `/api/admin/login` | None | Admin login, returns token |
| `POST` | `/api/admin/logout` | Admin | Invalidate admin token |
| `GET` | `/api/admin/verify` | Admin | Verify token validity |

### Voter Management

| Method | Endpoint | Auth | Description |
|--------|----------|------|-------------|
| `POST` | `/api/register` | Admin | Register voter with fingerprint ID |
| `DELETE` | `/api/register/:voterId` | Admin | Delete voter (resets on-chain flag) |
| `GET` | `/api/voters` | None | List all voters with vote status |

### Enrollment (Browser → ESP32)

| Method | Endpoint | Auth | Description |
|--------|----------|------|-------------|
| `POST` | `/api/admin/enroll` | Admin | Queue a fingerprint enrollment |
| `GET` | `/api/enroll/pending` | None | ESP32 polls for pending enrollments |
| `POST` | `/api/enroll/complete` | None | ESP32 reports enrollment result |

### Voting & Candidates

| Method | Endpoint | Auth | Description |
|--------|----------|------|-------------|
| `POST` | `/api/auth/fingerprint` | None | ESP32 authenticates a fingerprint |
| `POST` | `/api/vote` | Device | Cast a vote on-chain |
| `GET` | `/api/candidates` | None | List all active candidates |
| `POST` | `/api/candidates` | Admin | Add a new candidate |
| `PUT` | `/api/candidates/:id` | Admin | Rename a candidate |
| `DELETE` | `/api/candidates/:id` | Admin | Remove a candidate |
| `GET` | `/api/results` | None | Live voting results from blockchain |
| `GET` | `/api/votes/log` | None | Transaction log (tx hash, block #) |

### System & AI

| Method | Endpoint | Auth | Description |
|--------|----------|------|-------------|
| `POST` | `/api/heartbeat` | None | ESP32 device telemetry |
| `GET` | `/api/device/status` | None | Hardware status for dashboard |
| `GET` | `/api/blockchain/status` | None | Ganache connection check |
| `GET` | `/api/ai/anomalies` | None | AI anomaly detection results |

---

## AI Anomaly Detection

The system includes a real-time AI-powered anomaly detection engine that monitors voting patterns for suspicious activity.

### Detection Algorithms

| Algorithm | What It Detects | Trigger Condition |
|-----------|----------------|-------------------|
| **Rapid-Fire Detection** | Votes arriving too fast | < 3 seconds between consecutive votes |
| **Burst Detection** | Unusual voting surges | 5+ votes within a 30-second window |
| **Distribution Skew** | Lopsided vote distribution | One candidate has ≥ 70% of all votes |
| **Uniform Interval** | Bot-like voting patterns | Last 4-5 votes at nearly identical intervals |

### Severity Levels

- 🔴 **High** — Votes < 1s apart, 90%+ skew, or uniform bot-like intervals
- 🟠 **Medium** — Votes 1-3s apart, 70-90% skew, or moderate bursts
- 🟢 **Low** — Minor statistical deviations

Anomalies appear in the **AI Anomaly Monitor** panel on the admin dashboard with real-time counters, descriptions, and dismiss controls.

---

## Smart Contract

The `Voting.sol` contract (Solidity 0.8.17) handles all election logic on-chain:

### Functions

| Function | Access | Description |
|----------|--------|-------------|
| `addCandidate(name)` | Owner, Before Voting | Add a new candidate |
| `updateCandidate(id, newName)` | Owner, Before Voting | Rename a candidate |
| `removeCandidate(id)` | Owner, Before Voting | Soft-delete a candidate |
| `vote(candidateId, voterId)` | Anyone | Cast a vote (sets `votingStarted = true`) |
| `hasVoted(voterId)` | View | Check if voter has already voted |
| `getCandidate(id)` | View | Returns candidate name + vote count |
| `getCandidateCount()` | View | Total number of candidates |
| `isCandidateActive(id)` | View | Check if candidate is active |
| `votingStarted()` | View | Whether any vote has been cast |
| `resetVoter(voterId)` | Owner | Clear a single voter's flag |
| `resetElection()` | Owner | Reset all votes + unlock candidate editing |

### Events

- `CandidateAdded(id, name)` — New candidate registered
- `CandidateUpdated(id, newName)` — Candidate renamed
- `CandidateRemoved(id)` — Candidate deleted
- `VoteCast(voterId, candidateId)` — Vote recorded
- `VoterReset(voterId)` — Voter flag cleared
- `ElectionReset()` — Full election reset

### Key Design Decisions

- **`beforeVoting` modifier**: Prevents candidate manipulation after voting begins
- **Soft-delete**: Candidates are marked inactive, not removed from array (preserves IDs)
- **`votingStarted` flag**: Auto-set on first vote, cleared on election reset
- **String-based voter IDs**: Format `fp_XXX` maps fingerprint slot to voter

---

## Project Structure

```
voting-system/
├── contracts/
│   └── Voting.sol              # Main voting smart contract (Solidity 0.8.17)
│
├── blockchain/
│   ├── deploy.js               # Compile + deploy + seed candidates
│   ├── artifacts/
│   │   └── Voting.json         # Compiled ABI + bytecode
│   └── package.json
│
├── server/
│   ├── server.js               # Express API server (main backend)
│   ├── voters.json             # Voter registry (fingerprint → name mapping)
│   ├── .env                    # Config (contract address, admin credentials)
│   ├── package.json
│   └── public/
│       └── index.html          # Admin dashboard (single-page app, 2300+ lines)
│
├── firmware/
│   └── voting_system/
│       └── voting_system.ino   # ESP32 firmware (Arduino C++, 1500+ lines)
│
├── .gitignore
└── README.md
```

---

## Features

### 🔐 Security
- Biometric fingerprint authentication (R307/AS608 sensor)
- Device-secret authentication for ESP32 → Server communication
- Admin token-based access control with 24-hour expiration
- 60-second vote authorization window after fingerprint scan
- On-chain duplicate vote prevention (`hasVoted` mapping)
- Enrollment verification — sensor confirms template is searchable before registering

### ⛓️ Blockchain
- Solidity smart contract for immutable vote storage
- Real Ethereum transactions with tx hashes and block numbers
- On-chain vote counting (no server-side tallying possible)
- Candidate management locked after voting starts
- Election reset capability for system reuse

### 📺 Hardware (ESP32)
- Premium dark-themed TFT UI with gradient effects
- Animated fingerprint pulse on idle screen
- Touch-based candidate selection with visual feedback
- Auto touch calibration saved to NVS (non-volatile storage)
- WiFi auto-reconnect with retry logic
- 5-second heartbeat with full device telemetry
- Multi-attempt fingerprint verification (5 retries)

### 📊 Admin Dashboard
- Glassmorphic dark-mode UI with animated background orbs
- Real-time vote results with animated progress bars
- Blockchain connection status indicator (green/red)
- Hardware status panel (ESP32, fingerprint sensor, WiFi signal)
- Voter management (register, enroll fingerprint, delete)
- Candidate management (add, edit, delete — locked after voting)
- Blockchain transaction log with tx hashes and block numbers
- AI Anomaly Monitor panel with severity counters

### 🤖 AI
- 4-algorithm anomaly detection engine
- Real-time pattern analysis on every vote
- Dismissable alerts with severity classification (High/Medium/Low)
- Auto-resets with election reset

---

## Oral Viva Q&A Guide

### Q: What is the main objective of this project?
**A:** To build a secure, transparent electronic voting system where voter identity is verified through biometric fingerprint authentication, and all votes are recorded on an Ethereum blockchain to prevent tampering.

### Q: Why use blockchain for voting?
**A:** Blockchain provides immutability — once a vote is recorded, it cannot be altered or deleted. Each vote creates a transaction with a unique hash that can be verified. This ensures transparency and prevents vote manipulation.

### Q: How does the fingerprint authentication work?
**A:** The R307 optical sensor captures a fingerprint image, converts it into a mathematical template, and stores it in the sensor's flash memory. During verification, a new scan is compared against all stored templates using the `fingerFastSearch()` function. If a match is found with sufficient confidence, the voter is authenticated.

### Q: What is Ganache?
**A:** Ganache is a local Ethereum blockchain emulator. It runs on your computer and simulates a real Ethereum network with pre-funded accounts, instant mining, and full blockchain functionality. It's used for development and testing.

### Q: What is a Smart Contract?
**A:** A smart contract is self-executing code deployed on the blockchain. Our `Voting.sol` contract contains the election logic — adding candidates, recording votes, preventing double-voting. Once deployed, the contract code cannot be modified, ensuring fairness.

### Q: How is "one person, one vote" enforced?
**A:** At three levels: (1) The fingerprint sensor ensures only registered voters can vote, (2) The server maintains a voter registry mapping fingerprint IDs to voter identities, (3) The smart contract's `hasVoted` mapping prevents any voter ID from voting twice on-chain.

### Q: What is ethers.js?
**A:** ethers.js is a JavaScript library for interacting with the Ethereum blockchain. Our server uses it to deploy contracts, send transactions (votes), and read data (vote counts, candidate info) from the smart contract.

### Q: How does the AI anomaly detection work?
**A:** The AI engine runs 4 algorithms on every incoming vote: (1) Rapid-fire detection checks for unnaturally fast voting, (2) Burst detection monitors for sudden vote surges, (3) Distribution skew flags if one candidate gets an unrealistic percentage, (4) Uniform interval detection catches bot-like patterns. Alerts are categorized by severity (High/Medium/Low).

### Q: What is the role of the ESP32?
**A:** The ESP32 is the physical voting terminal. It connects the fingerprint sensor (UART), TFT touchscreen display (SPI), and WiFi to the server. It handles the entire voter interaction: fingerprint scan → authentication → candidate display → vote selection → submission.

### Q: What communication protocol is used between ESP32 and server?
**A:** HTTP REST API over WiFi. The ESP32 makes HTTP POST/GET requests to the Node.js server running on the local network.

### Q: What is the gas cost per vote?
**A:** On Ganache (test network), gas is free. Each vote transaction costs approximately 60,000-80,000 gas units. On a real Ethereum network, this would cost a small amount of ETH.

### Q: Can candidates be modified after voting starts?
**A:** No. The smart contract has a `beforeVoting` modifier that locks candidate add/edit/delete operations once the first vote is cast. This prevents manipulation during an active election. The admin must reset the election to unlock candidate editing.

### Q: What happens if the server goes down during voting?
**A:** Votes already recorded on the blockchain are safe and immutable. The ESP32 will show connection errors until the server is back. No votes are lost. The server is stateless — it reads all data from the blockchain on restart.

### Q: What databases does the system use?
**A:** The system uses (1) The Ethereum blockchain (via Ganache) for vote data, (2) A JSON file (`voters.json`) for the voter registry mapping fingerprint IDs to names, (3) The R307 sensor's internal flash for fingerprint templates.

---

## Limitations & Future Work

### Current Limitations
- Ganache is a local test blockchain — no true decentralization
- No HTTPS — communication runs over plain HTTP on LAN
- Device secret is hardcoded in firmware
- Admin credentials stored as plaintext in `.env`
- R307 sensor works best with index fingers only
- No automated unit/integration tests

### Future Improvements
- Deploy to Ethereum testnet (Sepolia) for real blockchain security
- Add HTTPS/TLS encryption for all communication
- Implement OTA (Over-The-Air) firmware updates for ESP32
- Add Gemini AI API for natural language election analysis
- Implement JWT tokens with bcrypt password hashing
- Add rate limiting (express-rate-limit, helmet)
- Support multiple voting devices (multi-ESP32)
- Add voter photo capture alongside fingerprint
- Build a mobile admin app (React Native)
- Add automated testing (Mocha/Chai for server, Hardhat for contract)

---

## Authors

- **KARAN KADAM** — Full Stack Development, Hardware Integration, Blockchain, AI

---

## License

This project is developed as a final year engineering project for academic purposes.
