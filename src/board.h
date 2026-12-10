#pragma once

#include <cstdint>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Basic constants. The board uses the classic 0x88 mailbox layout:
// square = rank * 16 + file, a1 = 0, h1 = 7, a8 = 112, h8 = 119.
// A square is on the board iff (sq & 0x88) == 0.
// ---------------------------------------------------------------------------
constexpr int WHITE = 0;
constexpr int BLACK = 1;

constexpr int EMPTY  = 0;
constexpr int PAWN   = 1;
constexpr int KNIGHT = 2;
constexpr int BISHOP = 3;
constexpr int ROOK   = 4;
constexpr int QUEEN  = 5;
constexpr int KING   = 6;

// Piece = (color << 3) | type
constexpr int W_PAWN   = 1;
constexpr int W_KNIGHT = 2;
constexpr int W_BISHOP = 3;
constexpr int W_ROOK   = 4;
constexpr int W_QUEEN  = 5;
constexpr int W_KING   = 6;
constexpr int B_PAWN   = 9;
constexpr int B_KNIGHT = 10;
constexpr int B_BISHOP = 11;
constexpr int B_ROOK   = 12;
constexpr int B_QUEEN  = 13;
constexpr int B_KING   = 14;

constexpr int CASTLE_WK = 1;
constexpr int CASTLE_WQ = 2;
constexpr int CASTLE_BK = 4;
constexpr int CASTLE_BQ = 8;

constexpr int FLAG_CAPTURE = 1;   // any capture (including en passant)
constexpr int FLAG_EP      = 2;   // en passant capture
constexpr int FLAG_DOUBLE  = 4;   // pawn double push
constexpr int FLAG_CASTLE  = 8;   // castling (king move)

inline constexpr int make_piece(int color, int type) { return (color << 3) | type; }
inline constexpr int piece_type(int piece) { return piece & 7; }
inline constexpr int piece_color(int piece) { return piece >> 3; }
inline constexpr bool on_board(int sq) { return (sq & 0x88) == 0; }
inline constexpr int file_of(int sq) { return sq & 7; }
inline constexpr int rank_of(int sq) { return sq >> 4; }
inline constexpr int make_square(int file, int rank) { return rank * 16 + file; }

// ---------------------------------------------------------------------------
// Move
// ---------------------------------------------------------------------------
struct Move {
    uint8_t from  = 0;
    uint8_t to    = 0;
    uint8_t promo = 0;   // piece type (KNIGHT..QUEEN) or 0
    uint8_t flags = 0;

    Move() = default;
    Move(int f, int t, int p = 0, int fl = 0)
        : from(static_cast<uint8_t>(f)),
          to(static_cast<uint8_t>(t)),
          promo(static_cast<uint8_t>(p)),
          flags(static_cast<uint8_t>(fl)) {}

    bool is_null() const { return from == to; }
    bool is_capture() const { return (flags & FLAG_CAPTURE) != 0; }
    bool is_promotion() const { return promo != 0; }

    bool operator==(const Move& o) const { return from == o.from && to == o.to && promo == o.promo; }
    bool operator!=(const Move& o) const { return !(*this == o); }
};

struct MoveList {
    Move moves[256];
    int count = 0;

    void add(const Move& m) { moves[count++] = m; }
    void clear() { count = 0; }
    Move& operator[](int i) { return moves[i]; }
    const Move& operator[](int i) const { return moves[i]; }
};

struct Undo {
    Move move;
    int captured = 0;
    int castling = 0;
    int ep_sq = -1;
    int halfmove = 0;
    uint64_t key = 0;
};

std::string square_to_string(int sq);
std::string move_to_string(const Move& m);

namespace Zobrist {
void init();
}

// ---------------------------------------------------------------------------
// Board
// ---------------------------------------------------------------------------
class Board {
public:
    Board();

    void set_startpos();
    bool set_fen(const std::string& fen);
    std::string get_fen() const;

    // Move generation. If captures_only is true, only captures and promotions are produced.
    void generate_pseudo_legal(MoveList& list, bool captures_only = false) const;
    void generate_legal_moves(MoveList& list);

    // make_move expects a pseudo-legal move; the caller must verify the mover's king is safe
    // afterwards (see is_square_attacked) or only pass legal moves.
    void make_move(const Move& m);
    void unmake_move();
    void make_null_move();
    void unmake_null_move();

    bool is_square_attacked(int sq, int by_color) const;
    bool in_check() const;
    bool is_checkmate();
    bool is_stalemate();
    bool is_draw_by_fifty() const;
    bool is_repetition() const;
    bool is_insufficient_material() const;
    bool has_non_pawn_material(int color) const;

    uint64_t perft(int depth);

    // Parses a move in UCI notation (e2e4, e7e8q) against the legal moves; returns a null Move on failure.
    Move parse_move(const std::string& text);

    std::string to_string() const;

    int piece_on(int sq) const { return board_[sq]; }
    int side_to_move() const { return side_; }
    int castling_rights() const { return castling_; }
    int ep_square() const { return ep_; }
    int halfmove_clock() const { return halfmove_; }
    int fullmove_number() const { return fullmove_; }
    int king_square(int color) const { return king_sq_[color]; }
    uint64_t hash() const { return key_; }

private:
    uint64_t compute_key() const;

    int board_[128] = {};
    int side_ = WHITE;
    int castling_ = 0;
    int ep_ = -1;
    int halfmove_ = 0;
    int fullmove_ = 1;
    int king_sq_[2] = {4, 116};
    uint64_t key_ = 0;
    std::vector<Undo> history_;
};
