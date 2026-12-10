#include "board.h"
#include "uci.h"

int main() {
    Zobrist::init();
    uci_loop();
    return 0;
}
