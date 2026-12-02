/*
    Stock Portfolio Optimization: Greedy vs. Dynamic Programming
    ---------------------------------------------------------
    C++17

    Input: one or more Yahoo Finance CSVs, e.g. AAPL.csv MSFT.csv.
    Yahoo/finance headers Date, Close, Adj Close, Price, Volume are supported.
    Ticker is inferred from the filename (AAPL.csv -> AAPL), or read from
    a Ticker/Symbol column when present. Adj Close is preferred over Close.
    Only dates shared by every input stock are used.

    Model:
      - Starting capital supplied by user
      - One stock at a time or cash
      - Fractional shares allowed
      - No transaction fees, taxes, short selling, or leverage
      - Trades are made at closing prices
      - Greedy uses yesterday's return to choose today's holding
      - DP uses all historical prices, producing a hindsight optimum
*/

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

using namespace std;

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

string trim(const string& s) {
    const size_t first = s.find_first_not_of(" \t\r\n");
    if (first == string::npos) return "";
    const size_t last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

// This simple parser supports ordinary CSV fields without embedded commas.
vector<string> splitCSV(const string& line) {
    vector<string> fields;
    string field;
    stringstream ss(line);
    while (getline(ss, field, ',')) {
        fields.push_back(trim(field));
    }
    return fields;
}

string lower(string value) {
    transform(value.begin(), value.end(), value.begin(),
              [](unsigned char c) { return static_cast<char>(tolower(c)); });
    return value;
}

string tickerFromFilename(const string& filename) {
    size_t slash = filename.find_last_of("/\\\\");
    string name = (slash == string::npos) ? filename : filename.substr(slash + 1);
    size_t dot = name.find_last_of('.');
    if (dot != string::npos) name = name.substr(0, dot);

    // Strip common download suffixes, e.g. "AMD Stock Price History".
    const string suffix = " Stock Price History";
    if (name.size() >= suffix.size() &&
        lower(name.substr(name.size() - suffix.size())) == lower(suffix)) {
        name.erase(name.size() - suffix.size());
    }
    return trim(name);
}

// Convert MM/DD/YYYY to YYYY-MM-DD so map ordering is chronological.
// Already ISO-formatted dates are retained.
string normalizeDate(const string& date) {
    if (date.size() == 10 && date[4] == '-' && date[7] == '-') {
        return date;
    }

    size_t firstSlash = date.find('/');
    size_t secondSlash = (firstSlash == string::npos)
        ? string::npos : date.find('/', firstSlash + 1);

    if (firstSlash != string::npos && secondSlash != string::npos) {
        try {
            int month = stoi(date.substr(0, firstSlash));
            int day = stoi(date.substr(firstSlash + 1,
                                       secondSlash - firstSlash - 1));
            int year = stoi(date.substr(secondSlash + 1));
            if (year < 100) year += (year >= 70 ? 1900 : 2000);

            if (month >= 1 && month <= 12 && day >= 1 && day <= 31) {
                ostringstream out;
                out << setfill('0') << setw(4) << year << "-"
                    << setw(2) << month << "-" << setw(2) << day;
                return out.str();
            }
        } catch (...) {
            // Leave unrecognized date strings unchanged.
        }
    }
    return date;
}

// Read a Yahoo Finance CSV (Date, Open, High, Low, Close, Adj Close, Volume),
// or a simple Date/Ticker/Close CSV. One ticker is inferred from each filename
// unless the file contains a Ticker or Symbol column.
MarketData loadMultipleCSV(const vector<string>& filenames) {
    if (filenames.empty()) {
        throw runtime_error("Provide at least one CSV filename.");
    }

    // ticker -> date -> closing price
    map<string, map<string, double>> pricesByTicker;

    for (const string& filename : filenames) {
        ifstream file(filename);
        if (!file) {
            throw runtime_error("Could not open CSV file: " + filename);
        }

        string headerLine;
        if (!getline(file, headerLine)) {
            throw runtime_error("CSV file is empty: " + filename);
        }
        // Remove UTF-8 BOM if present.
        if (headerLine.size() >= 3 &&
            static_cast<unsigned char>(headerLine[0]) == 0xEF &&
            static_cast<unsigned char>(headerLine[1]) == 0xBB &&
            static_cast<unsigned char>(headerLine[2]) == 0xBF) {
            headerLine.erase(0, 3);
        }

        vector<string> headers = splitCSV(headerLine);
        unordered_map<string, size_t> column;
        for (size_t i = 0; i < headers.size(); ++i) {
            column[lower(headers[i])] = i;
        }

        if (!column.count("date")) {
            throw runtime_error("No Date column found in " + filename);
        }

        size_t dateCol = column.at("date");
        size_t priceCol;
        // Prefer adjusted close when Yahoo provides it, otherwise use Close.
        if (column.count("adj close")) priceCol = column.at("adj close");
        else if (column.count("adjusted close")) priceCol = column.at("adjusted close");
        else if (column.count("close")) priceCol = column.at("close");
        // Some finance sites label the daily closing value simply "Price".
        else if (column.count("price")) priceCol = column.at("price");
        else throw runtime_error("No Close, Adj Close, or Price column in " + filename);

        bool hasTicker = column.count("ticker") || column.count("symbol");
        size_t tickerCol = 0;
        if (hasTicker) {
            tickerCol = column.count("ticker") ? column.at("ticker")
                                              : column.at("symbol");
        }
        string inferredTicker = tickerFromFilename(filename);

        string line;
        int lineNumber = 1;
        while (getline(file, line)) {
            ++lineNumber;
            if (trim(line).empty()) continue;
            vector<string> fields = splitCSV(line);
            if (fields.size() < headers.size()) {
                throw runtime_error("Not enough columns in " + filename +
                                   " at line " + to_string(lineNumber));
            }

            string date = normalizeDate(fields[dateCol]);
            string ticker = hasTicker ? fields[tickerCol] : inferredTicker;
            double close;
            try {
                close = stod(fields[priceCol]);
            } catch (...) {
                // Yahoo may include non-data rows; skip rows with invalid prices.
                continue;
            }

            if (date.empty() || ticker.empty() || close <= 0.0) continue;
            if (pricesByTicker[ticker].count(date)) {
                throw runtime_error("Duplicate price for " + ticker + " on " + date);
            }
            pricesByTicker[ticker][date] = close;
        }

        if (!hasTicker && (!pricesByTicker.count(inferredTicker) ||
                           pricesByTicker.at(inferredTicker).empty())) {
            throw runtime_error("No valid prices found in " + filename);
        }
    }

    if (pricesByTicker.empty()) {
        throw runtime_error("No usable stock price data found.");
    }

    MarketData data;
    for (const auto& stock : pricesByTicker) data.tickers.push_back(stock.first);

    // Use dates shared by every input ticker to ensure comparable daily prices.
    const auto& firstStock = pricesByTicker.begin()->second;
    for (const auto& dateEntry : firstStock) {
        bool presentInAll = true;
        for (const auto& stock : pricesByTicker) {
            if (!stock.second.count(dateEntry.first)) {
                presentInAll = false;
                break;
            }
        }
        if (presentInAll) data.dates.push_back(dateEntry.first);
    }

    if (data.dates.size() < 2) {
        throw runtime_error("The CSV files need at least two dates in common.");
    }

    for (const string& date : data.dates) {
        vector<double> dayPrices;
        for (const string& ticker : data.tickers) {
            dayPrices.push_back(pricesByTicker.at(ticker).at(date));
        }
        data.prices.push_back(dayPrices);
    }

    return data;
}

string money(double value) {
    ostringstream out;
    out << "$" << fixed << setprecision(2) << value;
    return out.str();
}

/*
    Greedy strategy:
    On each day d, select the stock with the highest return from day d-1
    to day d. Hold that stock from close d to close d+1.

    The decision for day d uses only prices through day d, so it does not
    look at the next day's price when choosing the stock.
*/
Result runGreedy(const MarketData& data, double startingCapital) {
    const int dayCount = static_cast<int>(data.prices.size());
    const int stockCount = static_cast<int>(data.tickers.size());

    double cashOrValue = startingCapital;
    Result result;
    result.actions.resize(dayCount - 1);
    int previousHolding = -1; // -1 represents cash

    for (int day = 1; day + 1 < dayCount; ++day) {
        int bestStock = -1;
        double bestPreviousReturn = 0.0; // cash is the fallback, return 0%

        for (int stock = 0; stock < stockCount; ++stock) {
            double previousReturn =
                data.prices[day][stock] / data.prices[day - 1][stock] - 1.0;

            if (previousReturn > bestPreviousReturn) {
                bestPreviousReturn = previousReturn;
                bestStock = stock;
            }
        }

        string action = data.dates[day] + ": ";
        if (previousHolding != bestStock) {
            if (previousHolding >= 0) {
                action += "SELL " + data.tickers[previousHolding];
                action += (bestStock == -1) ? " -> CASH" : "; ";
            }
            if (bestStock >= 0) {
                action += "BUY " + data.tickers[bestStock];
            }
            if (previousHolding == -1 && bestStock == -1) {
                action += "HOLD CASH";
            }
        } else {
            action += (bestStock == -1)
                ? "HOLD CASH"
                : "HOLD " + data.tickers[bestStock];
        }

        if (bestStock >= 0) {
            double nextDayRatio = data.prices[day + 1][bestStock] /
                                  data.prices[day][bestStock];
            cashOrValue *= nextDayRatio;
        }

        result.actions[day - 1] = action;
        previousHolding = bestStock;
    }

    result.finalValue = cashOrValue;
    return result;
}

/*
    Dynamic programming hindsight optimum.

    dp[day][stock] = best portfolio value at this day's close while
                     holding that stock.
    dp[day][cashState] = best portfolio value while holding cash.

    From one day's close to the next:
      - Keep cash (return 0%)
      - Move from cash into any stock
      - Keep or switch stocks

    Because trades happen at the previous close and today's close prices
    determine the day's return, this is a hindsight optimum over the
    supplied historical prices. It is not a predictive trading system.
*/
Result runDynamicProgramming(const MarketData& data, double startingCapital) {
    const int dayCount = static_cast<int>(data.prices.size());
    const int stockCount = static_cast<int>(data.tickers.size());
    const int cashState = stockCount;

    vector<vector<double>> dp(
        dayCount, vector<double>(stockCount + 1, 0.0));

    // Track previous state to reconstruct the best final path.
    vector<vector<int>> parent(
        dayCount, vector<int>(stockCount + 1, -1));

    dp[0][cashState] = startingCapital;

    for (int day = 1; day < dayCount; ++day) {
        // Cash can remain cash, or be obtained by selling a stock
        // at the previous day's close.
        double bestCash = dp[day - 1][cashState];
        int bestCashParent = cashState;

        for (int previousStock = 0; previousStock < stockCount;
             ++previousStock) {
            if (dp[day - 1][previousStock] > bestCash) {
                bestCash = dp[day - 1][previousStock];
                bestCashParent = previousStock;
            }
        }

        dp[day][cashState] = bestCash;
        parent[day][cashState] = bestCashParent;

        // Choose the best prior state, then apply this stock's daily return.
        for (int stock = 0; stock < stockCount; ++stock) {
            double ratio = data.prices[day][stock] /
                           data.prices[day - 1][stock];

            double bestPrevious = dp[day - 1][cashState];
            int bestPreviousState = cashState;

            for (int previousStock = 0; previousStock < stockCount;
                 ++previousStock) {
                if (dp[day - 1][previousStock] > bestPrevious) {
                    bestPrevious = dp[day - 1][previousStock];
                    bestPreviousState = previousStock;
                }
            }

            dp[day][stock] = bestPrevious * ratio;
            parent[day][stock] = bestPreviousState;
        }
    }

    int finalState = cashState;
    double bestFinal = dp[dayCount - 1][cashState];

    for (int stock = 0; stock < stockCount; ++stock) {
        if (dp[dayCount - 1][stock] > bestFinal) {
            bestFinal = dp[dayCount - 1][stock];
            finalState = stock;
        }
    }

    // Reconstruct state at each date.
    vector<int> states(dayCount, cashState);
    int state = finalState;

    for (int day = dayCount - 1; day >= 0; --day) {
        states[day] = state;
        if (day > 0) {
            state = parent[day][state];
        }
    }

    Result result;
    result.finalValue = bestFinal;
    result.actions.resize(dayCount - 1);

    for (int day = 1; day < dayCount; ++day) {
        int from = states[day - 1];
        int to = states[day];
        string action = data.dates[day - 1] + ": ";

        if (from != to) {
            if (from != cashState) {
                action += "SELL " + data.tickers[from];
                action += (to == cashState) ? " -> CASH" : "; ";
            }
            if (to != cashState) {
                action += "BUY " + data.tickers[to];
            }
        } else {
            action += (to == cashState)
                ? "HOLD CASH"
                : "HOLD " + data.tickers[to];
        }
        result.actions[day - 1] = action;
    }

    return result;
}

void printResult(const string& title, const Result& result,
                 double startingCapital) {
    cout << "\n=== " << title << " ===\n";
    cout << "Starting capital: " << money(startingCapital) << '\n';
    cout << "Final value:      " << money(result.finalValue) << '\n';
    cout << "Profit:           " << money(result.finalValue - startingCapital)
         << '\n';

    double percent = (result.finalValue / startingCapital - 1.0) * 100.0;
    cout << "Return:           " << fixed << setprecision(2)
         << percent << "%\n";
}

int main(int argc, char* argv[]) {
    try {
        vector<string> filenames;
        if (argc >= 2) {
            for (int i = 1; i < argc; ++i) filenames.push_back(argv[i]);
        } else {
            filenames.push_back("stocks.csv");
        }

        cout << "Stock Portfolio Optimizer\n";
        cout << "Input CSV files: " << filenames.size() << '\n';
        for (const string& filename : filenames) cout << "  " << filename << '\n';

        MarketData data = loadMultipleCSV(filenames);

        cout << "Trading days: " << data.dates.size() << '\n';
        cout << "Stocks:       " << data.tickers.size() << '\n';

        cout << "Enter starting capital in dollars: ";
        double capital;
        if (!(cin >> capital) || capital <= 0.0) {
            cerr << "Starting capital must be a positive number.\n";
            return 1;
        }

        Result greedy = runGreedy(data, capital);
        Result optimal = runDynamicProgramming(data, capital);

        printResult("Greedy Strategy", greedy, capital);
        printResult("Dynamic Programming (historical optimum)", optimal,
                    capital);

        cout << "\nDP minus greedy: "
             << money(optimal.finalValue - greedy.finalValue) << '\n';

        cout << "\nGreedy trade log (SELL/BUY shown when holdings change):\n";
        for (const string& action : greedy.actions) {
            cout << "  " << action << '\n';
        }

        cout << "\nDP trade log (SELL/BUY shown when holdings change):\n";
        for (const string& action : optimal.actions) {
            cout << "  " << action << '\n';
        }

        cout << "\nNote: DP uses the complete historical dataset and is a "
                "hindsight benchmark.\n";
    } catch (const exception& ex) {
        cerr << "Error: " << ex.what() << '\n';
        return 1;
    }

    return 0;
}
