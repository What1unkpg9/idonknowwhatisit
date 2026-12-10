#include "board.h"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace {

uint64_t g_piece_keys[16][128];
uint64_t g_side_key = 0;
uint64_t g_castle_keys[16];
uint64_t g_ep_keys[8];
int g_castle_mask[128];
bool g_ready = false;

const int KNIGHT_OFFSETS[8] = {-33, -31, -18, -14, 14, 18, 31, 33};
const int KING_OFFSETS[8]   = {-17, -16, -15, -1, 1, 15, 16, 17};
const int BISHOP_DIRS[4]    = {-17, -15, 15, 17};
const int ROOK_DIRS[4]      = {-16, -1, 1, 16};

uint64_t splitmix64(uint64_t& state) {
    uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

int char_to_piece(char c) {
    switch (c) {
        case 'P': return W_PAWN;
        case 'N': return W_KNIGHT;
        case 'B': return W_BISHOP;
        case 'R': return W_ROOK;
        case 'Q': return W_QUEEN;
        case 'K': return W_KING;
        case 'p': return B_PAWN;
        case 'n': return B_KNIGHT;
        case 'b': return B_BISHOP;
        case 'r': return B_ROOK;
        case 'q': return B_QUEEN;
        case 'k': return B_KING;
        default:  return EMPTY;
    }
}

char piece_to_char(int piece) {
    static const char* const symbols = ".PNBRQK..pnbrqk";
    if (piece < 0 || piece > 14) return '?';
    return symbols[piece];
}

void add_promotions(MoveList& list, int from, int to, int flags) {
    list.add(Move(from, to, QUEEN, flags));
    list.add(Move(from, to, ROOK, flags));
    list.add(Move(from, to, BISHOP, flags));
    list.add(Move(from, to, KNIGHT, flags));
}

} // namespace

namespace Zobrist {
void init() {
    if (g_ready) return;
    uint64_t seed = 0x1234ABCD5678EF01ULL;
    for (int p = 0; p < 16; ++p)
        for (int s = 0; s < 128; ++s)
            g_piece_keys[p][s] = splitmix64(seed);
    g_side_key = splitmix64(seed);
    for (int i = 0; i < 16; ++i) g_castle_keys[i] = splitmix64(seed);
    for (int i = 0; i < 8; ++i) g_ep_keys[i] = splitmix64(seed);

    for (int s = 0; s < 128; ++s) g_castle_mask[s] = 15;
    g_castle_mask[0]   &= ~CASTLE_WQ;
    g_castle_mask[4]   &= ~(CASTLE_WK | CASTLE_WQ);
    g_castle_mask[7]   &= ~CASTLE_WK;
    g_castle_mask[112] &= ~CASTLE_BQ;
    g_castle_mask[116] &= ~(CASTLE_BK | CASTLE_BQ);
    g_castle_mask[119] &= ~CASTLE_BK;
    g_ready = true;
}
} // namespace Zobrist

std::string square_to_string(int sq) {
    std::string s;
    s += static_cast<char>('a' + file_of(sq));
    s += static_cast<char>('1' + rank_of(sq));
    return s;
}

std::string move_to_string(const Move& m) {
    if (m.is_null()) return "0000";
    std::string s = square_to_string(m.from) + square_to_string(m.to);
    switch (m.promo) {
        case QUEEN:  s += 'q'; break;
        case ROOK:   s += 'r'; break;
        case BISHOP: s += 'b'; break;
        case KNIGHT: s += 'n'; break;
        default: break;
    }
    return s;
}

Board::Board() {
    Zobrist::init();
    set_startpos();
}

void Board::set_startpos() {
    set_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
}

uint64_t Board::compute_key() const {
    uint64_t k = 0;
    for (int sq = 0; sq < 128; ++sq) {
        if (sq & 0x88) continue;
        if (board_[sq] != EMPTY) k ^= g_piece_keys[board_[sq]][sq];
    }
    if (side_ == BLACK) k ^= g_side_key;
    k ^= g_castle_keys[castling_];
    if (ep_ >= 0) k ^= g_ep_keys[file_of(ep_)];
    return k;
}

bool Board::set_fen(const std::string& fen) {
    std::istringstream ss(fen);
    std::string placement, stm, castle, ep;
    if (!(ss >> placement >> stm)) return false;
    if (!(ss >> castle)) castle = "-";
    if (!(ss >> ep)) ep = "-";
    int half = 0;
    int full = 1;
    if (!(ss >> half)) half = 0;
    if (!(ss >> full)) full = 1;
    if (half < 0) half = 0;
    if (full < 1) full = 1;

    int tmp[128];
    std::fill(tmp, tmp + 128, 0);
    int ksq[2] = {-1, -1};
    int king_count[2] = {0, 0};
    int f = 0;
    int r = 7;
    for (char c : placement) {
        if (c == '/') {
            if (f != 8 || r == 0) return false;
            f = 0;
            --r;
        } else if (c >= '1' && c <= '8') {
            f += c - '0';
            if (f > 8) return false;
        } else {
            const int p = char_to_piece(c);
            if (p == EMPTY || f >= 8) return false;
            if (piece_type(p) == PAWN && (r == 0 || r == 7)) return false;
            const int sq = make_square(f, r);
            tmp[sq] = p;
            if (piece_type(p) == KING) {
                ++king_count[piece_color(p)];
                ksq[piece_color(p)] = sq;
            }
            ++f;
        }
    }
    if (r != 0 || f != 8) return false;
    if (king_count[WHITE] != 1 || king_count[BLACK] != 1) return false;

    int side = WHITE;
    if (stm == "w") side = WHITE;
    else if (stm == "b") side = BLACK;
    else return false;

    int cast = 0;
    if (castle != "-") {
        for (char c : castle) {
            switch (c) {
                case 'K': cast |= CASTLE_WK; break;
                case 'Q': cast |= CASTLE_WQ; break;
                case 'k': cast |= CASTLE_BK; break;
                case 'q': cast |= CASTLE_BQ; break;
                default: return false;
            }
        }
    }
    if (tmp[4] != W_KING || tmp[7] != W_ROOK)   cast &= ~CASTLE_WK;
    if (tmp[4] != W_KING || tmp[0] != W_ROOK)   cast &= ~CASTLE_WQ;
    if (tmp[116] != B_KING || tmp[119] != B_ROOK) cast &= ~CASTLE_BK;
    if (tmp[116] != B_KING || tmp[112] != B_ROOK) cast &= ~CASTLE_BQ;

    int ep_sq = -1;
    if (ep != "-") {
        if (ep.size() != 2 || ep[0] < 'a' || ep[0] > 'h' || ep[1] < '1' || ep[1] > '8') return false;
        const char expected_rank = (side == WHITE) ? '6' : '3';
        if (ep[1] == expected_rank) ep_sq = make_square(ep[0] - 'a', ep[1] - '1');
    }

    const Board backup = *this;
    std::copy(tmp, tmp + 128, board_);
    side_ = side;
    castling_ = cast;
    ep_ = ep_sq;
    halfmove_ = half;
    fullmove_ = full;
    king_sq_[WHITE] = ksq[WHITE];
    king_sq_[BLACK] = ksq[BLACK];
    history_.clear();

    // The side that is NOT to move must not be in check.
    if (is_square_attacked(king_sq_[side_ ^ 1], side_)) {
        *this = backup;
        return false;
    }
    key_ = compute_key();
    return true;
}

std::string Board::get_fen() const {
    std::string fen;
    for (int r = 7; r >= 0; --r) {
        int empty = 0;
        for (int f = 0; f < 8; ++f) {
            const int p = board_[make_square(f, r)];
            if (p == EMPTY) {
                ++empty;
            } else {
                if (empty > 0) {
                    fen += static_cast<char>('0' + empty);
                    empty = 0;
                }
                fen += piece_to_char(p);
            }
        }
        if (empty > 0) fen += static_cast<char>('0' + empty);
        if (r > 0) fen += '/';
    }
    fen += (side_ == WHITE) ? " w " : " b ";
    if (castling_ == 0) {
        fen += '-';
    } else {
        if (castling_ & CASTLE_WK) fen += 'K';
        if (castling_ & CASTLE_WQ) fen += 'Q';
        if (castling_ & CASTLE_BK) fen += 'k';
        if (castling_ & CASTLE_BQ) fen += 'q';
    }
    fen += ' ';
    fen += (ep_ >= 0) ? square_to_string(ep_) : std::string("-");
    fen += ' ';
    fen += std::to_string(halfmove_);
    fen += ' ';
    fen += std::to_string(fullmove_);
    return fen;
}

bool Board::is_square_attacked(int sq, int by) const {
    // Pawns
    if (by == WHITE) {
        int s = sq - 15;
        if (on_board(s) && board_[s] == W_PAWN) return true;
        s = sq - 17;
        if (on_board(s) && board_[s] == W_PAWN) return true;
    } else {
        int s = sq + 15;
        if (on_board(s) && board_[s] == B_PAWN) return true;
        s = sq + 17;
        if (on_board(s) && board_[s] == B_PAWN) return true;
    }

    // Knights
    const int knight = make_piece(by, KNIGHT);
    for (int i = 0; i < 8; ++i) {
        const int s = sq + KNIGHT_OFFSETS[i];
        if (on_board(s) && board_[s] == knight) return true;
    }

    // King
    const int king = make_piece(by, KING);
    for (int i = 0; i < 8; ++i) {
        const int s = sq + KING_OFFSETS[i];
        if (on_board(s) && board_[s] == king) return true;
    }

    // Diagonal sliders
    const int bishop = make_piece(by, BISHOP);
    const int queen = make_piece(by, QUEEN);
    for (int i = 0; i < 4; ++i) {
        int s = sq + BISHOP_DIRS[i];
        while (on_board(s)) {
            const int p = board_[s];
            if (p != EMPTY) {
                if (p == bishop || p == queen) return true;
                break;
            }
            s += BISHOP_DIRS[i];
        }
    }

    // Straight sliders
    const int rook = make_piece(by, ROOK);
    for (int i = 0; i < 4; ++i) {
        int s = sq + ROOK_DIRS[i];
        while (on_board(s)) {
            const int p = board_[s];
            if (p != EMPTY) {
                if (p == rook || p == queen) return true;
                break;
            }
            s += ROOK_DIRS[i];
        }
    }
    return false;
}

bool Board::in_check() const {
    return is_square_attacked(king_sq_[side_], side_ ^ 1);
}

void Board::generate_pseudo_legal(MoveList& list, bool captures_only) const {
    const int us = side_;
    const int them = us ^ 1;
    const int pawn_dir = (us == WHITE) ? 16 : -16;
    const int start_rank = (us == WHITE) ? 1 : 6;
    const int promo_rank = (us == WHITE) ? 6 : 1;

    for (int sq = 0; sq < 128; ++sq) {
        if (sq & 0x88) {
            sq += 7;
            continue;
        }
        const int p = board_[sq];
        if (p == EMPTY || piece_color(p) != us) continue;
        const int type = piece_type(p);

        if (type == PAWN) {
            const int to = sq + pawn_dir;
            const bool promoting = (rank_of(sq) == promo_rank);
            if (board_[to] == EMPTY) {
                if (promoting) {
                    add_promotions(list, sq, to, 0);
                } else if (!captures_only) {
                    list.add(Move(sq, to));
                    if (rank_of(sq) == start_rank && board_[to + pawn_dir] == EMPTY)
                        list.add(Move(sq, to + pawn_dir, 0, FLAG_DOUBLE));
                }
            }
            const int cap_offsets[2] = {pawn_dir - 1, pawn_dir + 1};
            for (int i = 0; i < 2; ++i) {
                const int t = sq + cap_offsets[i];
                if (!on_board(t)) continue;
                const int tp = board_[t];
                if (tp != EMPTY) {
                    if (piece_color(tp) == them) {
                        if (promoting) add_promotions(list, sq, t, FLAG_CAPTURE);
                        else list.add(Move(sq, t, 0, FLAG_CAPTURE));
                    }
                } else if (t == ep_) {
                    list.add(Move(sq, t, 0, FLAG_CAPTURE | FLAG_EP));
                }
            }
        } else if (type == KNIGHT || type == KING) {
            const int* offsets = (type == KNIGHT) ? KNIGHT_OFFSETS : KING_OFFSETS;
            for (int i = 0; i < 8; ++i) {
                const int t = sq + offsets[i];
                if (!on_board(t)) continue;
                const int tp = board_[t];
                if (tp == EMPTY) {
                    if (!captures_only) list.add(Move(sq, t));
                } else if (piece_color(tp) == them) {
                    list.add(Move(sq, t, 0, FLAG_CAPTURE));
                }
            }
        } else {
            const int* dirs = KING_OFFSETS;
            int ndirs = 8;
            if (type == BISHOP) {
                dirs = BISHOP_DIRS;
                ndirs = 4;
            } else if (type == ROOK) {
                dirs = ROOK_DIRS;
                ndirs = 4;
            }
            for (int i = 0; i < ndirs; ++i) {
                int t = sq + dirs[i];
                while (on_board(t)) {
                    const int tp = board_[t];
                    if (tp == EMPTY) {
                        if (!captures_only) list.add(Move(sq, t));
                    } else {
                        if (piece_color(tp) == them) list.add(Move(sq, t, 0, FLAG_CAPTURE));
                        break;
                    }
                    t += dirs[i];
                }
            }
        }
    }

    // Castling: king and rook on their home squares, empty path, and the king may not
    // start on, pass through or land on an attacked square.
    if (!captures_only) {
        if (us == WHITE) {
            if ((castling_ & CASTLE_WK) && board_[4] == W_KING && board_[7] == W_ROOK &&
                board_[5] == EMPTY && board_[6] == EMPTY &&
                !is_square_attacked(4, BLACK) && !is_square_attacked(5, BLACK) && !is_square_attacked(6, BLACK))
                list.add(Move(4, 6, 0, FLAG_CASTLE));
            if ((castling_ & CASTLE_WQ) && board_[4] == W_KING && board_[0] == W_ROOK &&
                board_[1] == EMPTY && board_[2] == EMPTY && board_[3] == EMPTY &&
                !is_square_attacked(4, BLACK) && !is_square_attacked(3, BLACK) && !is_square_attacked(2, BLACK))
                list.add(Move(4, 2, 0, FLAG_CASTLE));
        } else {
            if ((castling_ & CASTLE_BK) && board_[116] == B_KING && board_[119] == B_ROOK &&
                board_[117] == EMPTY && board_[118] == EMPTY &&
                !is_square_attacked(116, WHITE) && !is_square_attacked(117, WHITE) && !is_square_attacked(118, WHITE))
                list.add(Move(116, 118, 0, FLAG_CASTLE));
            if ((castling_ & CASTLE_BQ) && board_[116] == B_KING && board_[112] == B_ROOK &&
                board_[113] == EMPTY && board_[114] == EMPTY && board_[115] == EMPTY &&
                !is_square_attacked(116, WHITE) && !is_square_attacked(115, WHITE) && !is_square_attacked(114, WHITE))
                list.add(Move(116, 114, 0, FLAG_CASTLE));
        }
    }
}

void Board::generate_legal_moves(MoveList& out) {
    out.clear();
    MoveList pseudo;
    generate_pseudo_legal(pseudo, false);
    const int us = side_;
    for (int i = 0; i < pseudo.count; ++i) {
        make_move(pseudo[i]);
        if (!is_square_attacked(king_sq_[us], us ^ 1)) out.add(pseudo[i]);
        unmake_move();
    }
}

void Board::make_move(const Move& m) {
    const int us = side_;
    const int from = m.from;
    const int to = m.to;
    const int piece = board_[from];

    int captured = board_[to];
    int cap_sq = to;
    if (m.flags & FLAG_EP) {
        cap_sq = to + ((us == WHITE) ? -16 : 16);
        captured = board_[cap_sq];
    }

    Undo u;
    u.move = m;
    u.captured = captured;
    u.castling = castling_;
    u.ep_sq = ep_;
    u.halfmove = halfmove_;
    u.key = key_;
    history_.push_back(u);

    if (ep_ >= 0) key_ ^= g_ep_keys[file_of(ep_)];
    key_ ^= g_castle_keys[castling_];

    if (captured != EMPTY) {
        key_ ^= g_piece_keys[captured][cap_sq];
        board_[cap_sq] = EMPTY;
    }

    key_ ^= g_piece_keys[piece][from];
    board_[from] = EMPTY;
    const int placed = m.promo ? make_piece(us, m.promo) : piece;
    board_[to] = placed;
    key_ ^= g_piece_keys[placed][to];

    if (piece_type(piece) == KING) king_sq_[us] = to;

    if (m.flags & FLAG_CASTLE) {
        const int rook_from = (to > from) ? ((from & 0x70) | 7) : (from & 0x70);
        const int rook_to = (from + to) / 2;
        const int rook = board_[rook_from];
        board_[rook_from] = EMPTY;
        board_[rook_to] = rook;
        key_ ^= g_piece_keys[rook][rook_from];
        key_ ^= g_piece_keys[rook][rook_to];
    }

    castling_ &= g_castle_mask[from] & g_castle_mask[to];
    key_ ^= g_castle_keys[castling_];

    if (m.flags & FLAG_DOUBLE) {
        ep_ = (from + to) / 2;
        key_ ^= g_ep_keys[file_of(ep_)];
    } else {
        ep_ = -1;
    }

    if (piece_type(piece) == PAWN || captured != EMPTY) halfmove_ = 0;
    else ++halfmove_;
    if (us == BLACK) ++fullmove_;

    side_ ^= 1;
    key_ ^= g_side_key;
}

void Board::unmake_move() {
    const Undo u = history_.back();
    history_.pop_back();
    const Move m = u.move;

    side_ ^= 1;
    const int us = side_;
    if (us == BLACK) --fullmove_;

    int piece = board_[m.to];
    if (m.promo) piece = make_piece(us, PAWN);

    board_[m.from] = piece;
    if (m.flags & FLAG_EP) {
        board_[m.to] = EMPTY;
        const int cap_sq = m.to + ((us == WHITE) ? -16 : 16);
        board_[cap_sq] = u.captured;
    } else {
        board_[m.to] = u.captured;
    }

    if (piece_type(piece) == KING) king_sq_[us] = m.from;

    if (m.flags & FLAG_CASTLE) {
        const int rook_from = (m.to > m.from) ? ((m.from & 0x70) | 7) : (m.from & 0x70);
        const int rook_to = (m.from + m.to) / 2;
        board_[rook_from] = board_[rook_to];
        board_[rook_to] = EMPTY;
    }

    castling_ = u.castling;
    ep_ = u.ep_sq;
    halfmove_ = u.halfmove;
    key_ = u.key;
}

void Board::make_null_move() {
    Undo u;
    u.move = Move();
    u.captured = EMPTY;
    u.castling = castling_;
    u.ep_sq = ep_;
    u.halfmove = halfmove_;
    u.key = key_;
    history_.push_back(u);

    if (ep_ >= 0) {
        key_ ^= g_ep_keys[file_of(ep_)];
        ep_ = -1;
    }
    side_ ^= 1;
    key_ ^= g_side_key;
    halfmove_ = 0;
}

void Board::unmake_null_move() {
    const Undo u = history_.back();
    history_.pop_back();
    side_ ^= 1;
    ep_ = u.ep_sq;
    halfmove_ = u.halfmove;
    key_ = u.key;
}

bool Board::is_checkmate() {
    if (!in_check()) return false;
    MoveList list;
    generate_legal_moves(list);
    return list.count == 0;
}

bool Board::is_stalemate() {
    if (in_check()) return false;
    MoveList list;
    generate_legal_moves(list);
    return list.count == 0;
}

bool Board::is_draw_by_fifty() const {
    return halfmove_ >= 100;
}

bool Board::is_repetition() const {
    const int n = static_cast<int>(history_.size());
    const int limit = std::min(halfmove_, n);
    for (int k = 2; k <= limit; k += 2) {
        if (history_[n - k].key == key_) return true;
    }
    return false;
}

bool Board::is_insufficient_material() const {
    int minors = 0;
    for (int sq = 0; sq < 128; ++sq) {
        if (sq & 0x88) {
            sq += 7;
            continue;
        }
        const int t = piece_type(board_[sq]);
        if (t == PAWN || t == ROOK || t == QUEEN) return false;
        if (t == KNIGHT || t == BISHOP) ++minors;
    }
    return minors <= 1;
}

bool Board::has_non_pawn_material(int color) const {
    for (int sq = 0; sq < 128; ++sq) {
        if (sq & 0x88) {
            sq += 7;
            continue;
        }
        const int p = board_[sq];
        if (p == EMPTY || piece_color(p) != color) continue;
        const int t = piece_type(p);
        if (t == KNIGHT || t == BISHOP || t == ROOK || t == QUEEN) return true;
    }
    return false;
}

uint64_t Board::perft(int depth) {
    if (depth <= 0) return 1;
    MoveList list;
    generate_pseudo_legal(list, false);
    const int us = side_;
    uint64_t nodes = 0;
    for (int i = 0; i < list.count; ++i) {
        make_move(list[i]);
        if (!is_square_attacked(king_sq_[us], us ^ 1)) {
            nodes += (depth == 1) ? 1 : perft(depth - 1);
        }
        unmake_move();
    }
    return nodes;
}

Move Board::parse_move(const std::string& text) {
    if (text.size() < 4) return Move();
    const int ff = text[0] - 'a';
    const int fr = text[1] - '1';
    const int tf = text[2] - 'a';
    const int tr = text[3] - '1';
    if (ff < 0 || ff > 7 || tf < 0 || tf > 7 || fr < 0 || fr > 7 || tr < 0 || tr > 7) return Move();
    const int from = make_square(ff, fr);
    const int to = make_square(tf, tr);

    int promo = 0;
    if (text.size() >= 5) {
        switch (std::tolower(static_cast<unsigned char>(text[4]))) {
            case 'q': promo = QUEEN; break;
            case 'r': promo = ROOK; break;
            case 'b': promo = BISHOP; break;
            case 'n': promo = KNIGHT; break;
            default: return Move();
        }
    }

    MoveList list;
    generate_legal_moves(list);
    for (int i = 0; i < list.count; ++i) {
        const Move& m = list[i];
        if (m.from == from && m.to == to && m.promo == promo) return m;
    }
    return Move();
}

std::string Board::to_string() const {
    std::string s;
    for (int r = 7; r >= 0; --r) {
        s += static_cast<char>('1' + r);
        s += " |";
        for (int f = 0; f < 8; ++f) {
            s += ' ';
            s += piece_to_char(board_[make_square(f, r)]);
        }
        s += '\n';
    }
    s += "   ----------------\n";
    s += "    a b c d e f g h\n";
    s += "Fen: " + get_fen() + "\n";
    std::ostringstream ss;
    ss << std::hex << key_;
    s += "Key: " + ss.str();
    return s;
}
