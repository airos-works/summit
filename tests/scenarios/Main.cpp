#include "Scenario.h"
#include <iostream>

int main(int argc, char** argv)
{
    if (argc != 3) return 2;
    scenario::fixtures = argv[2];
    for (auto* test = scenario::Case::first; test; test = test->next) {
        if (std::string_view(argv[1]) != test->name) continue;
        try {
            test->run();
            return 0;
        } catch (const std::exception& problem) {
            std::cerr << test->name << ": " << problem.what() << '\n';
            return 1;
        }
    }
    std::cerr << "Unknown scenario " << argv[1] << '\n';
    return 2;
}
