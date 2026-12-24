#include <iostream>
#include <vector>
using namespace std;

static void store_scores(vector<int> &scores)
{
    for (int i = 0; i < 3; i++) {
        scores[i] = (i + 1) * 30;
    }
}

int main()
{
    cout << "Recording scores" << endl;
    vector<int> scores(3);
    store_scores(scores);
    int total = scores[0] + scores[1] + scores[2];
    cout << "Total: " << total << endl;
    return 0;
}
