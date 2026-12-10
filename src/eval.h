#pragma once

#include "board.h"

// Simple material values (centipawns) indexed by piece type. Used for move ordering and pruning.
constexpr int SIMPLE_VALUE[7] = {0, 100, 320, 330, 500, 900, 0};

// Static evaluation in centipawns from the point of view of the side to move.
// Material + PeSTO-style piece-square tables, interpolated between middlegame and endgame.
int evaluate(const Board& board);
