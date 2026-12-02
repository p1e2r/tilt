// Proves every level is solvable and prints its par (minimum moves) and the optimal route.
#include <cstdio>
#include "../src/levels.h"
using namespace tilt;

int main() {
    int fails = 0, i = 0;
    for (const Level& L : allLevels()) {
        i++;
        State s = startState(L);
        if (settle(L, s) == Outcome::Dead) { printf("%2d %-16s START IS FATAL\n", i, L.name.c_str()); fails++; continue; }
        if (L.ex < 0) { printf("%2d %-16s NO EXIT\n", i, L.name.c_str()); fails++; continue; }
        Solution sol = solve(L, s);
        if (!sol.solvable) { printf("%2d %-16s UNSOLVABLE (explored %zu)\n", i, L.name.c_str(), sol.explored); fails++; continue; }
        // Replay to make sure the route really wins.
        State r = s; Outcome o = Outcome::Alive;
        for (Action a : sol.moves) o = apply(L, r, a);
        if (o != Outcome::Won) { printf("%2d %-16s REPLAY FAILED\n", i, L.name.c_str()); fails++; continue; }
        int shifts = 0;
        for (Action a : sol.moves) if (a != Action::WalkLeft && a != Action::WalkRight) shifts++;
        printf("%2d %-16s par %2zu (shifts %2d, states %6zu): ", i, L.name.c_str(), sol.moves.size(), shifts, sol.explored);
        for (Action a : sol.moves) {
            const char* c = a == Action::WalkLeft ? "<" : a == Action::WalkRight ? ">" : a == Action::ShiftLeft ? "Q" : a == Action::ShiftRight ? "E" : "W";
            printf("%s", c);
        }
        printf("\n");
    }
    printf(fails ? "FAILED: %d level(s)\n" : "ALL LEVELS SOLVABLE\n", fails);
    return fails ? 1 : 0;
}
