#include "uci.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <iostream>
#include <vector>

namespace {

const char* const ENGINE_NAME = "NovaChess 1.0";
const char* const ENGINE_AUTHOR = "NovaChess Developers";

std::string to_lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

void uci_loop() {
    // The engine owns large search tables, so keep it on the heap.
    std::unique_ptr<UCI> engine(new UCI());
    engine->loop();
}

UCI::UCI() : search_(new Search()) {}

UCI::~UCI() {
    stop_search();
}

void UCI::stop_search() {
    search_->request_stop();
    if (worker_.joinable()) worker_.join();
}

void UCI::loop() {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream iss(line);
        std::string cmd;
        if (!(iss >> cmd)) continue;

        if (cmd == "uci") {
            handle_uci();
        } else if (cmd == "isready") {
            uci_print("readyok");
        } else if (cmd == "ucinewgame") {
            stop_search();
            board_.set_startpos();
            search_->clear();
        } else if (cmd == "setoption") {
            handle_setoption(iss);
        } else if (cmd == "position") {
            handle_position(iss);
        } else if (cmd == "go") {
            handle_go(iss);
        } else if (cmd == "stop") {
            stop_search();
        } else if (cmd == "perft") {
            int depth = 1;
            iss >> depth;
            handle_perft(depth);
        } else if (cmd == "d") {
            uci_print(board_.to_string());
        } else if (cmd == "quit") {
            break;
        }
        // Unknown commands are silently ignored, as required by the UCI protocol.
    }
    stop_search();
}

void UCI::handle_uci() {
    uci_print(std::string("id name ") + ENGINE_NAME);
    uci_print(std::string("id author ") + ENGINE_AUTHOR);
    uci_print("option name Hash type spin default 64 min 1 max 2048");
    uci_print("option name Clear Hash type button");
    uci_print("uciok");
}

void UCI::handle_setoption(std::istringstream& iss) {
    std::string word;
    std::string name;
    std::string value;
    int mode = 0;   // 0 = before "name", 1 = reading name, 2 = reading value
    while (iss >> word) {
        if (mode == 0 && word == "name") {
            mode = 1;
        } else if (mode == 1 && word == "value") {
            mode = 2;
        } else if (mode == 1) {
            if (!name.empty()) name += ' ';
            name += word;
        } else if (mode == 2) {
            if (!value.empty()) value += ' ';
            value += word;
        }
    }
    name = to_lower(name);

    if (name == "hash") {
        stop_search();
        try {
            int mb = std::stoi(value);
            mb = std::max(1, std::min(2048, mb));
            search_->set_hash_size(static_cast<size_t>(mb));
        } catch (...) {
            uci_print("info string invalid Hash value");
        }
    } else if (name == "clear hash") {
        stop_search();
        search_->clear();
    }
}

void UCI::handle_position(std::istringstream& iss) {
    stop_search();

    std::vector<std::string> tokens;
    std::string t;
    while (iss >> t) tokens.push_back(t);

    Board nb;
    size_t i = 0;
    if (i < tokens.size() && tokens[i] == "startpos") {
        nb.set_startpos();
        ++i;
    } else if (i < tokens.size() && tokens[i] == "fen") {
        ++i;
        std::string fen;
        while (i < tokens.size() && tokens[i] != "moves") {
            fen += tokens[i];
            fen += ' ';
            ++i;
        }
        if (!nb.set_fen(fen)) {
            uci_print("info string invalid FEN: " + fen);
            return;
        }
    } else {
        return;
    }

    if (i < tokens.size() && tokens[i] == "moves") {
        ++i;
        for (; i < tokens.size(); ++i) {
            const Move m = nb.parse_move(tokens[i]);
            if (m.is_null()) {
                uci_print("info string illegal move: " + tokens[i]);
                break;
            }
            nb.make_move(m);
        }
    }
    board_ = nb;
}

void UCI::handle_go(std::istringstream& iss) {
    stop_search();

    int64_t wtime = -1;
    int64_t btime = -1;
    int64_t winc = 0;
    int64_t binc = 0;
    int64_t movetime = -1;
    int movestogo = 0;
    int depth = -1;
    uint64_t nodes = 0;
    bool infinite = false;

    std::string tok;
    while (iss >> tok) {
        if (tok == "wtime") iss >> wtime;
        else if (tok == "btime") iss >> btime;
        else if (tok == "winc") iss >> winc;
        else if (tok == "binc") iss >> binc;
        else if (tok == "movestogo") iss >> movestogo;
        else if (tok == "movetime") iss >> movetime;
        else if (tok == "depth") iss >> depth;
        else if (tok == "nodes") iss >> nodes;
        else if (tok == "infinite") infinite = true;
        else if (tok == "perft") {
            int d = 1;
            iss >> d;
            handle_perft(d);
            return;
        }
        // "ponder", "searchmoves", "mate" and unknown tokens are ignored.
    }

    const int us = board_.side_to_move();
    const int64_t time_left = (us == WHITE) ? wtime : btime;
    const int64_t inc = std::max<int64_t>(0, (us == WHITE) ? winc : binc);

    SearchLimits lim;
    lim.infinite = infinite;
    if (depth > 0) lim.max_depth = depth;
    lim.max_nodes = nodes;

    if (!infinite) {
        if (movetime > 0) {
            lim.hard_time = std::max<int64_t>(1, movetime - 10);
            lim.soft_time = 0;
        } else if (time_left >= 0) {
            const int64_t overhead = 30;
            const int64_t avail = std::max<int64_t>(1, time_left - overhead);
            const int64_t divisor = (movestogo > 0) ? std::min(movestogo, 40) : 30;
            int64_t soft = avail / divisor + inc * 3 / 4;
            soft = std::min(soft, avail * 8 / 10);
            soft = std::max<int64_t>(1, soft);
            int64_t hard = std::min(soft * 3, avail * 9 / 10);
            hard = std::max(hard, soft);
            lim.soft_time = soft;
            lim.hard_time = hard;
        } else if (depth <= 0 && nodes == 0) {
            lim.infinite = true;   // plain "go" behaves like "go infinite"
        }
    }

    search_->clear_stop();
    Board copy = board_;
    const bool wait_for_stop = lim.infinite;
    Search* searcher = search_.get();
    worker_ = std::thread([searcher, copy, lim, wait_for_stop]() mutable {
        const Move best = searcher->think(copy, lim);
        if (wait_for_stop) {
            // UCI: in infinite mode, bestmove must not be sent before "stop".
            while (!searcher->stop_requested())
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        uci_print("bestmove " + move_to_string(best));
    });
}

void UCI::handle_perft(int depth) {
    stop_search();
    if (depth < 1) depth = 1;

    const auto start = std::chrono::steady_clock::now();
    MoveList list;
    board_.generate_legal_moves(list);

    uint64_t total = 0;
    for (int i = 0; i < list.count; ++i) {
        const Move m = list[i];
        board_.make_move(m);
        const uint64_t n = (depth > 1) ? board_.perft(depth - 1) : 1;
        board_.unmake_move();
        total += n;
        uci_print(move_to_string(m) + ": " + std::to_string(n));
    }

    const int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    const uint64_t nps = (ms > 0) ? total * 1000ULL / static_cast<uint64_t>(ms) : total * 1000ULL;
    uci_print("");
    uci_print("Nodes searched: " + std::to_string(total));
    uci_print("Time: " + std::to_string(ms) + " ms, NPS: " + std::to_string(nps));
}
