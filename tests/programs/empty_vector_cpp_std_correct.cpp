#include <iostream>
#include <vector>

static void store_scores(std::vector<int> &scores)
{
    for (int i = 0; i < 3; i++) {
        scores[i] = (i + 1) * 30;
    }
}

int main()
{
    std::cout << "Recording scores" << std::endl;
    std::vector<int> scores(3);
    store_scores(scores);
    int total = scores[0] + scores[1] + scores[2];
    std::cout << "Total: " << total << std::endl;
    return 0;
}
