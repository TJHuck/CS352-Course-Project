#include <algorithm>
#include <cmath>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

//There are a couple of things to note about this implementation.
//Specifically, I will be linking where we learned about some of these ideas. 


using namespace std;

//We chose to use vector to store our data because it is a dynamic array that can grow and shrink in size at runtime.
//https://www.geeksforgeeks.org/cpp/vector-in-cpp-stl/

struct MarketData {
    vector<string> dates;
    vector<string> tickers;
    // prices[day][stock]
    vector<vector<double>> prices;
};

struct Result {
    double finalValue = 0.0;
    vector<string> actions;
};

string trim(string s) {
    s.erase(0, s.find_first_not_of(" \t\r\n"));  //<string>
    s.erase(s.find_last_not_of(" \t\r\n") + 1);
    return s;
};