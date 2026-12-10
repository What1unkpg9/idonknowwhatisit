#pragma once

#include "board.h"
#include "search.h"

#include <memory>
#include <sstream>
#include <string>
#include <thread>

// Runs the UCI protocol loop on stdin/stdout until "quit" or EOF.
void uci_loop();

class UCI {
public:
    UCI();
    ~UCI();
    UCI(const UCI&) = delete;
    UCI& operator=(const UCI&) = delete;

    void loop();

private:
    void handle_uci();
    void handle_setoption(std::istringstream& iss);
    void handle_position(std::istringstream& iss);
    void handle_go(std::istringstream& iss);
    void handle_perft(int depth);
    void stop_search();

    Board board_;
    std::unique_ptr<Search> search_;
    std::thread worker_;
};
