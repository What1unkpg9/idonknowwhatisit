#include "search.h"

#include "eval.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <sstream>
#include <utility>

void uci_print(const std::string& line) {
    static std::mutex mtx;
    std::lock_guard<std::mutex> lock(mtx);
    std::cout << line << '\n' << std::flush;
}

// ---------------------------------------------------------------------------
// Transposition table
// ---------------------------------------------------------------------------
TranspositionTable::TranspositionTable() {
    resize(64);
}

void TranspositionTable::resize(size_t megabytes) {
    if (megabytes < 1) megabytes = 1;
    const size_t count = (megabytes * 1024 * 1024) / sizeof(TTEntry);
    size_t n = 1;
    while (n * 2 <= count) n *= 2;
    table_.assign(n, TTEntry());
    mask_ = n - 1;
}

void TranspositionTable::clear() {
    std::fill(table_.begin(), table_.end(), TTEntry());
}

bool TranspositionTable::probe(uint64_t key, int ply, TTEntry& out) const {
    const TTEntry& e = table_[static_cast<size_t>(key & mask_)];
    if (e.flag == TT_NONE || e.key != key) return false;
    out = e;
    if (out.score >= MATE_BOUND) out.score -= ply;
    else if (out.score <= -MATE_BOUND) out.score += ply;
    return true;
}

void TranspositionTable::store(uint64_t key, const Move& move, int score, int depth, uint8_t flag, int ply) {
    TTEntry& e = table_[static_cast<size_t>(key & mask_)];
    // Keep a deeper entry of the same position unless the new result is exact.
    if (e.flag != TT_NONE && e.key == key && depth < e.depth && flag != TT_EXACT) return;

    Move keep = move;
    if (keep.is_null() && e.key == key) keep = e.move;

    if (score >= MATE_BOUND) score += ply;
    else if (score <= -MATE_BOUND) score -= ply;

    e.key = key;
    e.move = keep;
    e.score = score;
    e.depth = static_cast<int16_t>(depth);
    e.flag = flag;
}

int TranspositionTable::hashfull() const {
    const size_t samples = std::min<size_t>(1000, table_.size());
    if (samples == 0) return 0;
    size_t used = 0;
    for (size_t i = 0; i < samples; ++i)
        if (table_[i].flag != TT_NONE) ++used;
    return static_cast<int>(used * 1000 / samples);
}

// ---------------------------------------------------------------------------
// Search
// ---------------------------------------------------------------------------
Search::Search() {
    std::fill(&history_[0][0][0], &history_[0][0][0] + 2 * 128 * 128, 0);
    std::fill(pv_len_, pv_len_ + MAX_PLY + 2, 0);
}

void Search::set_hash_size(size_t megabytes) {
    tt_.resize(megabytes);
}

void Search::clear_heuristics() {
    std::fill(&history_[0][0][0], &history_[0][0][0] + 2 * 128 * 128, 0);
    for (int i = 0; i < MAX_PLY + 2; ++i) {
        killers_[i][0] = Move();
        killers_[i][1] = Move();
    }
}

void Search::clear() {
    tt_.clear();
    clear_heuristics();
}

int64_t Search::elapsed_ms() const {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_).count();
}

void Search::check_time() {
    if (stop_flag_.load(std::memory_order_relaxed)) {
        stopped_ = true;
        return;
    }
    if (completed_depth_ < 1) return;   // always finish depth 1 so we have a move
    if (limits_.max_nodes != 0 && nodes_ >= limits_.max_nodes) {
        stopped_ = true;
        return;
    }
    if (limits_.hard_time > 0 && elapsed_ms() >= limits_.hard_time) stopped_ = true;
}

void Search::score_moves(const MoveList& list, int* scores, const Move& tt_move, int ply) const {
    const int us = board_->side_to_move();
    for (int i = 0; i < list.count; ++i) {
        const Move& m = list[i];
        int s;
        if (m == tt_move) {
            s = 2000000;
        } else if (m.is_capture()) {
            const int victim = (m.flags & FLAG_EP) ? PAWN : piece_type(board_->piece_on(m.to));
            const int attacker = piece_type(board_->piece_on(m.from));
            s = 1000000 + victim * 16 - attacker + (m.promo ? 500 : 0);   // MVV-LVA
        } else if (m.is_promotion()) {
            s = 900000 + m.promo;
        } else if (m == killers_[ply][0]) {
            s = 800000;
        } else if (m == killers_[ply][1]) {
            s = 790000;
        } else {
            s = history_[us][m.from][m.to];
        }
        scores[i] = s;
    }
}

int Search::quiescence(int alpha, int beta, int ply) {
    pv_len_[ply] = 0;
    if (stopped_) return 0;
    ++nodes_;
    if ((nodes_ & 2047) == 0) {
        check_time();
        if (stopped_) return 0;
    }
    if (ply >= MAX_PLY - 1) return evaluate(*board_);

    const int stand_pat = evaluate(*board_);
    if (stand_pat >= beta) return stand_pat;
    if (stand_pat > alpha) alpha = stand_pat;
    int best = stand_pat;

    MoveList list;
    board_->generate_pseudo_legal(list, true);
    int scores[256];
    score_moves(list, scores, Move(), ply);

    const int us = board_->side_to_move();
    for (int i = 0; i < list.count; ++i) {
        int bi = i;
        for (int j = i + 1; j < list.count; ++j)
            if (scores[j] > scores[bi]) bi = j;
        std::swap(list.moves[i], list.moves[bi]);
        std::swap(scores[i], scores[bi]);

        const Move m = list[i];

        // Delta pruning
        if (!m.is_promotion()) {
            const int victim = (m.flags & FLAG_EP) ? PAWN : piece_type(board_->piece_on(m.to));
            if (stand_pat + SIMPLE_VALUE[victim] + 200 < alpha) continue;
        }

        board_->make_move(m);
        if (board_->is_square_attacked(board_->king_square(us), us ^ 1)) {
            board_->unmake_move();
            continue;
        }
        const int score = -quiescence(-beta, -alpha, ply + 1);
        board_->unmake_move();
        if (stopped_) return 0;

        if (score > best) {
            best = score;
            if (score > alpha) {
                alpha = score;
                if (alpha >= beta) break;
            }
        }
    }
    return best;
}

int Search::negamax(int depth, int alpha, int beta, int ply, bool allow_null) {
    pv_len_[ply] = 0;
    if (stopped_) return 0;

    if (ply > 0) {
        if (board_->halfmove_clock() >= 100 || board_->is_repetition() || board_->is_insufficient_material())
            return 0;
    }
    if (ply >= MAX_PLY - 1) return evaluate(*board_);

    const int us = board_->side_to_move();
    const bool in_check = board_->in_check();
    if (in_check) ++depth;   // check extension

    if (depth <= 0) return quiescence(alpha, beta, ply);

    ++nodes_;
    if ((nodes_ & 2047) == 0) {
        check_time();
        if (stopped_) return 0;
    }

    // Mate distance pruning
    if (ply > 0) {
        alpha = std::max(alpha, -MATE_SCORE + ply);
        beta = std::min(beta, MATE_SCORE - ply - 1);
        if (alpha >= beta) return alpha;
    }

    const bool pv_node = (beta - alpha) > 1;
    const int alpha_orig = alpha;

    // Transposition table
    Move tt_move;
    TTEntry entry;
    if (tt_.probe(board_->hash(), ply, entry)) {
        tt_move = entry.move;
        if (!pv_node && ply > 0 && entry.depth >= depth) {
            if (entry.flag == TT_EXACT) return entry.score;
            if (entry.flag == TT_LOWER && entry.score >= beta) return entry.score;
            if (entry.flag == TT_UPPER && entry.score <= alpha) return entry.score;
        }
    }

    if (!pv_node && !in_check) {
        const int static_eval = evaluate(*board_);

        // Reverse futility pruning
        if (depth <= 3 && beta > -MATE_BOUND && beta < MATE_BOUND && static_eval - 150 * depth >= beta)
            return static_eval - 150 * depth;

        // Null move pruning
        if (allow_null && depth >= 3 && static_eval >= beta && board_->has_non_pawn_material(us)) {
            const int reduction = 2 + depth / 4;
            board_->make_null_move();
            const int score = -negamax(depth - 1 - reduction, -beta, -beta + 1, ply + 1, false);
            board_->unmake_null_move();
            if (stopped_) return 0;
            if (score >= beta) return (score >= MATE_BOUND) ? beta : score;
        }
    }

    MoveList list;
    board_->generate_pseudo_legal(list, false);
    int scores[256];
    score_moves(list, scores, tt_move, ply);

    int best = -INF_SCORE;
    Move best_move;
    int legal = 0;

    for (int i = 0; i < list.count; ++i) {
        int bi = i;
        for (int j = i + 1; j < list.count; ++j)
            if (scores[j] > scores[bi]) bi = j;
        std::swap(list.moves[i], list.moves[bi]);
        std::swap(scores[i], scores[bi]);

        const Move m = list[i];
        const bool quiet = !m.is_capture() && !m.is_promotion();

        board_->make_move(m);
        if (board_->is_square_attacked(board_->king_square(us), us ^ 1)) {
            board_->unmake_move();
            continue;
        }
        ++legal;

        int score;
        if (legal == 1) {
            score = -negamax(depth - 1, -beta, -alpha, ply + 1, true);
        } else {
            int reduction = 0;
            if (depth >= 3 && legal >= 4 && quiet && !in_check && !board_->in_check()) {
                reduction = 1;
                if (legal >= 10) ++reduction;
            }
            score = -negamax(depth - 1 - reduction, -alpha - 1, -alpha, ply + 1, true);
            if (score > alpha && reduction > 0)
                score = -negamax(depth - 1, -alpha - 1, -alpha, ply + 1, true);
            if (score > alpha && score < beta)
                score = -negamax(depth - 1, -beta, -alpha, ply + 1, true);
        }
        board_->unmake_move();
        if (stopped_) return 0;

        if (score > best) {
            best = score;
            best_move = m;
            if (score > alpha) {
                alpha = score;
                pv_[ply][0] = m;
                for (int k = 0; k < pv_len_[ply + 1]; ++k) pv_[ply][k + 1] = pv_[ply + 1][k];
                pv_len_[ply] = pv_len_[ply + 1] + 1;

                if (alpha >= beta) {
                    if (quiet) {
                        if (m != killers_[ply][0]) {
                            killers_[ply][1] = killers_[ply][0];
                            killers_[ply][0] = m;
                        }
                        int& h = history_[us][m.from][m.to];
                        h = std::min(h + depth * depth, 600000);
                    }
                    break;
                }
            }
        }
    }

    if (legal == 0) return in_check ? (-MATE_SCORE + ply) : 0;

    uint8_t flag = TT_UPPER;
    if (best >= beta) flag = TT_LOWER;
    else if (best > alpha_orig) flag = TT_EXACT;
    tt_.store(board_->hash(), best_move, best, depth, flag, ply);

    return best;
}

void Search::print_info(int depth, int score) const {
    const int64_t t = elapsed_ms();
    const uint64_t nps = (t > 0) ? (nodes_ * 1000ULL / static_cast<uint64_t>(t)) : nodes_ * 1000ULL;
    std::ostringstream ss;
    ss << "info depth " << depth << " score ";
    if (std::abs(score) >= MATE_BOUND) {
        const int plies = MATE_SCORE - std::abs(score);
        const int moves = (plies + 1) / 2;
        ss << "mate " << (score > 0 ? moves : -moves);
    } else {
        ss << "cp " << score;
    }
    ss << " nodes " << nodes_ << " nps " << nps << " time " << t << " hashfull " << tt_.hashfull() << " pv";
    for (int i = 0; i < pv_len_[0]; ++i) ss << ' ' << move_to_string(pv_[0][i]);
    uci_print(ss.str());
}

Move Search::think(Board& board, const SearchLimits& limits) {
    board_ = &board;
    limits_ = limits;
    stopped_ = false;
    nodes_ = 0;
    completed_depth_ = 0;
    start_ = std::chrono::steady_clock::now();

    for (int i = 0; i < MAX_PLY + 2; ++i) {
        killers_[i][0] = Move();
        killers_[i][1] = Move();
        pv_len_[i] = 0;
    }
    // Age the history table between searches.
    int* h = &history_[0][0][0];
    for (int i = 0; i < 2 * 128 * 128; ++i) h[i] /= 2;

    MoveList root;
    board.generate_legal_moves(root);
    if (root.count == 0) return Move();

    Move best = root[0];
    const int max_depth = std::max(1, std::min(limits.max_depth, MAX_PLY - 8));

    for (int depth = 1; depth <= max_depth; ++depth) {
        const int score = negamax(depth, -INF_SCORE, INF_SCORE, 0, false);
        if (stopped_) break;

        completed_depth_ = depth;
        if (pv_len_[0] > 0) best = pv_[0][0];
        print_info(depth, score);

        if (limits_.soft_time > 0 && static_cast<double>(elapsed_ms()) >= static_cast<double>(limits_.soft_time) * 0.6)
            break;
        if (limits_.max_nodes != 0 && nodes_ >= limits_.max_nodes) break;
        if (stop_flag_.load()) break;
        // Forced single reply under a real clock: no need to think long.
        if (root.count == 1 && !limits_.infinite && (limits_.soft_time > 0) && depth >= 4) break;
    }
    return best;
}
