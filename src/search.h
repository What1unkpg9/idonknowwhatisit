#pragma once

#include "board.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

constexpr int MAX_PLY = 128;
constexpr int INF_SCORE = 32000;
constexpr int MATE_SCORE = 31000;
constexpr int MATE_BOUND = MATE_SCORE - MAX_PLY;

// Thread-safe line output to stdout (always flushed). Used by the search and the UCI loop.
void uci_print(const std::string& line);

struct SearchLimits {
    int max_depth = 64;
    int64_t soft_time = 0;     // ms; 0 = none. Checked between iterations.
    int64_t hard_time = 0;     // ms; 0 = none. Checked inside the search.
    uint64_t max_nodes = 0;    // 0 = unlimited
    bool infinite = false;
};

// ---------------------------------------------------------------------------
// Transposition table
// ---------------------------------------------------------------------------
constexpr uint8_t TT_NONE  = 0;
constexpr uint8_t TT_EXACT = 1;
constexpr uint8_t TT_LOWER = 2;   // score is a lower bound (fail-high)
constexpr uint8_t TT_UPPER = 3;   // score is an upper bound (fail-low)

struct TTEntry {
    uint64_t key = 0;
    Move move;
    int32_t score = 0;
    int16_t depth = 0;
    uint8_t flag = TT_NONE;
};

class TranspositionTable {
public:
    TranspositionTable();
    void resize(size_t megabytes);
    void clear();
    bool probe(uint64_t key, int ply, TTEntry& out) const;
    void store(uint64_t key, const Move& move, int score, int depth, uint8_t flag, int ply);
    int hashfull() const;

private:
    std::vector<TTEntry> table_;
    size_t mask_ = 0;
};

// ---------------------------------------------------------------------------
// Search
// ---------------------------------------------------------------------------
class Search {
public:
    Search();

    void set_hash_size(size_t megabytes);
    void clear();                       // new game: clear TT and heuristics

    void request_stop() { stop_flag_.store(true); }
    void clear_stop() { stop_flag_.store(false); }
    bool stop_requested() const { return stop_flag_.load(); }

    // Blocking iterative-deepening search. Returns a null Move if there are no legal moves.
    Move think(Board& board, const SearchLimits& limits);

    uint64_t nodes() const { return nodes_; }

private:
    int negamax(int depth, int alpha, int beta, int ply, bool allow_null);
    int quiescence(int alpha, int beta, int ply);
    void score_moves(const MoveList& list, int* scores, const Move& tt_move, int ply) const;
    void check_time();
    int64_t elapsed_ms() const;
    void print_info(int depth, int score) const;
    void clear_heuristics();

    Board* board_ = nullptr;
    SearchLimits limits_;
    TranspositionTable tt_;
    std::atomic<bool> stop_flag_{false};
    bool stopped_ = false;
    uint64_t nodes_ = 0;
    int completed_depth_ = 0;
    std::chrono::steady_clock::time_point start_;

    Move killers_[MAX_PLY + 2][2];
    int history_[2][128][128];
    Move pv_[MAX_PLY + 2][MAX_PLY + 2];
    int pv_len_[MAX_PLY + 2];
};
