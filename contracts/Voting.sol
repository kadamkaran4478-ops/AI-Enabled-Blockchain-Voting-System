// SPDX-License-Identifier: MIT
pragma solidity 0.8.17;

contract Voting {
    address public owner;
    bool public votingStarted; // True after the first vote is cast

    struct Candidate {
        string name;
        uint256 voteCount;
        bool active; // Soft-delete flag
    }

    Candidate[] public candidates;
    mapping(string => bool) public hasVoted; // voterId => voted?
    string[] public voterIds; // track all voter IDs for reset

    event CandidateAdded(uint256 candidateId, string name);
    event CandidateUpdated(uint256 candidateId, string newName);
    event CandidateRemoved(uint256 candidateId);
    event VoteCast(string voterId, uint256 candidateId);
    event VoterReset(string voterId);
    event ElectionReset();

    modifier onlyOwner() {
        require(msg.sender == owner, "Only owner can call this");
        _;
    }

    modifier beforeVoting() {
        require(!votingStarted, "Cannot modify candidates after voting has started");
        _;
    }

    constructor() {
        owner = msg.sender;
        votingStarted = false;
    }

    /// @notice Add a new candidate (owner only, before voting starts)
    function addCandidate(string memory _name) public onlyOwner beforeVoting {
        candidates.push(Candidate({name: _name, voteCount: 0, active: true}));
        emit CandidateAdded(candidates.length - 1, _name);
    }

    /// @notice Update a candidate's name (owner only, before voting starts)
    function updateCandidate(uint256 _candidateId, string memory _newName) public onlyOwner beforeVoting {
        require(_candidateId < candidates.length, "Invalid candidate ID");
        require(candidates[_candidateId].active, "Candidate is deleted");
        candidates[_candidateId].name = _newName;
        emit CandidateUpdated(_candidateId, _newName);
    }

    /// @notice Soft-delete a candidate (owner only, before voting starts)
    function removeCandidate(uint256 _candidateId) public onlyOwner beforeVoting {
        require(_candidateId < candidates.length, "Invalid candidate ID");
        require(candidates[_candidateId].active, "Candidate already deleted");
        candidates[_candidateId].active = false;
        emit CandidateRemoved(_candidateId);
    }

    /// @notice Cast a vote (one vote per voter ID)
    function vote(uint256 _candidateId, string memory _voterId) public {
        require(_candidateId < candidates.length, "Invalid candidate ID");
        require(candidates[_candidateId].active, "Candidate is not active");
        require(!hasVoted[_voterId], "Voter has already voted");

        if (!votingStarted) {
            votingStarted = true;
        }

        hasVoted[_voterId] = true;
        voterIds.push(_voterId);
        candidates[_candidateId].voteCount += 1;

        emit VoteCast(_voterId, _candidateId);
    }

    /// @notice Reset a single voter's hasVoted flag (owner only)
    function resetVoter(string memory _voterId) public onlyOwner {
        hasVoted[_voterId] = false;
        emit VoterReset(_voterId);
    }

    /// @notice Reset the entire election (owner only)
    /// Clears all votes, resets counts, and unlocks candidate editing
    function resetElection() public onlyOwner {
        for (uint256 i = 0; i < voterIds.length; i++) {
            hasVoted[voterIds[i]] = false;
        }
        for (uint256 i = 0; i < candidates.length; i++) {
            candidates[i].voteCount = 0;
        }
        delete voterIds;
        votingStarted = false; // Unlock candidate editing
        emit ElectionReset();
    }

    /// @notice Get candidate info by ID
    function getCandidate(uint256 _candidateId)
        public
        view
        returns (string memory name, uint256 voteCount)
    {
        require(_candidateId < candidates.length, "Invalid candidate ID");
        Candidate storage c = candidates[_candidateId];
        return (c.name, c.voteCount);
    }

    /// @notice Get total number of candidates (including inactive)
    function getCandidateCount() public view returns (uint256) {
        return candidates.length;
    }

    /// @notice Check if a candidate is active
    function isCandidateActive(uint256 _candidateId) public view returns (bool) {
        require(_candidateId < candidates.length, "Invalid candidate ID");
        return candidates[_candidateId].active;
    }
}
