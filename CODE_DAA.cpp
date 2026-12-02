 // run_tests.cpp - the full automated test suite.
//   Part A  trace case files in tests/cases, each run with all 4 algorithms
//   Part B  activity and case-file loaders: valid and invalid inputs
//   Part C  string matching: hand cases + random cases vs the naive oracle
//   Part D  fast power vs a plain loop
//   Part E  burst window: hand cases + 3 algorithms agree on random data
//   Part F  sorting and binary search vs std::sort / a linear count (oracles)
//   Part G  investigation desk: sample day, matching vs brute force, knapsack vs brute force
//   Part H  random networks: 4 trail algorithms agree, every trail is valid
//   Part I  stress: 100,000-account network
// Usage: run_tests [cases-folder]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "../src/bankdata.h"
#include "../src/benchmark.h"
#include "../src/burst.h"
#include "../src/cases.h"
#include "../src/dp.h"
#include "../src/investigate.h"
#include "../src/patterns.h"
#include "../src/sorting.h"
#include "../src/trail.h"

namespace fs = std::filesystem;

static int g_pass = 0, g_total = 0;

static void check(bool ok, const std::string& label, const std::string& detail = "") {
    g_total++;
    if (ok) g_pass++;
    std::cout << (ok ? "PASS " : "FAIL ") << label << "\n";
    if (!ok && !detail.empty()) std::cout << "     " << detail << "\n";
}

static std::string readFile(const std::string& path) {
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static std::string oneLine(std::string s) {
    std::replace(s.begin(), s.end(), '\n', '|');
    return s;
}

static std::string tempFile(const std::string& name, const std::string& content) {
    std::string path = (fs::temp_directory_path() / ("fraudscope_" + name)).string();
    std::ofstream(path) << content;
    return path;
}

// What `fraudscope <file> <algo>` prints.
static std::string runCase(const std::string& path, const std::string& algo) {
    Network net;
    std::string err;
    if (!loadNetwork(path, net, err)) return "ERROR: " + err + "\n";
    return runTrace(net, algo);
}

// ------------------------------------------------------------------ A
static void partA(const std::string& dir) {
    std::cout << "\n== Part A: trace cases (" << dir << ") ==\n";
    std::vector<std::string> files;
    if (fs::exists(dir))
        for (const auto& e : fs::directory_iterator(dir))
            if (e.path().extension() == ".txt") files.push_back(e.path().string());
    std::sort(files.begin(), files.end());
    if (files.empty()) check(false, "found case files in " + dir);
    for (const std::string& f : files) {
        std::string expected = readFile(f.substr(0, f.size() - 4) + ".expected");
        for (const char* algo : {"array", "heap", "bellman", "floyd"}) {
            std::string got = runCase(f, algo);
            check(got == expected, fs::path(f).filename().string() + " [" + algo + "]",
                  "expected " + oneLine(expected) + " got " + oneLine(got));
        }
    }
}

// ------------------------------------------------------------------ B
static void partB() {
    std::cout << "\n== Part B: activity and case file loaders ==\n";
    std::vector<Activity> a;
    std::string err;
    bool ok = loadActivity(tempFile("act1.txt", "2\n0 LNPAT 3 1 -2 3\n1 DW 1 5\n"), 4, a, err);
    check(ok && a.size() == 2 && a[0].events == "LNPAT" && a[0].hourlyFlow.size() == 3 && a[1].hourlyFlow[0] == 5,
          "activity: valid file loads", err);
    struct Bad {
        const char* name;
        const char* text;
        const char* want;
    };
    std::vector<Bad> bad = {
        {"unknown event letter", "1\n0 LNXZ 1 4\n", "unknown event letter 'X'"},
        {"account outside network", "1\n9 LL 1 4\n", "account must be between 0 and 3"},
        {"hours count too short", "1\n0 LL 3 4 5\n", "file ended early"},
        {"zero hours", "1\n0 LL 0\n", "number of hours must be between 1"},
    };
    for (const Bad& b : bad) {
        err.clear();
        bool r = loadActivity(tempFile("actbad.txt", b.text), 4, a, err);
        check(!r && err.find(b.want) != std::string::npos, std::string("activity: rejects ") + b.name, err);
    }

    CaseBook book;
    err.clear();
    ok = loadCaseBook(tempFile("book1.txt", "1\n2 TM Priya_Rawat\n2\nT 3 100 50\nM 2 40 90\n5\n"), book, err);
    check(ok && book.team.size() == 1 && book.team[0].name == "Priya Rawat" && book.cases.size() == 2 &&
              book.cases[1].risk == 90 && book.budgetHours == 5,
          "cases: valid file loads (underscores become spaces)", err);
    std::vector<Bad> badBooks = {
        {"unknown skill", "1\n1 TZ A\n0\n5\n", "unknown skill 'Z'"},
        {"bad case type", "1\n1 T A\n1\nX 3 10 10\n5\n", "case type must be one of"},
        {"risk above 100", "1\n1 T A\n1\nT 3 10 101\n5\n", "risk must be between 0 and 100"},
        {"zero hours", "1\n1 T A\n1\nT 0 10 10\n5\n", "hours must be between 1"},
        {"missing budget", "1\n1 T A\n1\nT 3 10 10\n", "file ended early, expected team hours budget"},
    };
    for (const Bad& b : badBooks) {
        err.clear();
        bool r = loadCaseBook(tempFile("bookbad.txt", b.text), book, err);
        check(!r && err.find(b.want) != std::string::npos, std::string("cases: rejects ") + b.name, err);
    }
    err.clear();
    Network unused;
    check(!loadNetwork("no/such/file.txt", unused, err) && err.find("cannot open") != std::string::npos,
          "network: missing file gives a clear error", err);
}

// ------------------------------------------------------------------ C
static void partC() {
    std::cout << "\n== Part C: string matching ==\n";
    auto all3 = [](const std::string& t, const std::string& p, const std::vector<int>& want, const std::string& label) {
        bool ok = naiveSearch(t, p) == want && kmpSearch(t, p) == want && rabinKarpSearch(t, p) == want;
        check(ok, label);
    };
    all3("LLNPATLC", "NPAT", {2}, "one signature in the middle");
    all3("SSSSSS", "SSSSS", {0, 1}, "overlapping matches are all found");
    all3("DWDWDWDW", "DWDW", {0, 2, 4}, "repeated mule pattern, overlaps");
    all3("LLLL", "NPAT", {}, "no match");
    all3("NPA", "NPAT", {}, "pattern longer than the log");
    all3("", "NPAT", {}, "empty log");
    all3("NPAT", "", {}, "empty pattern finds nothing");
    all3("NPAT", "NPAT", {0}, "log equals pattern");
    std::vector<int> lps = buildLps("ABABCABAB");
    check(lps == std::vector<int>({0, 0, 1, 2, 0, 1, 2, 3, 4}), "KMP failure table of ABABCABAB is 0 0 1 2 0 1 2 3 4");
    check(buildLps("SSSST") == std::vector<int>({0, 1, 2, 3, 0}), "KMP failure table of SSSST is 0 1 2 3 0");

    std::mt19937 rng(7);
    int agree = 0, trials = 600;
    for (int i = 0; i < trials; i++) {
        std::string alpha = i % 2 ? "DW" : "LNPAT";  // tiny alphabets make many partial matches
        int n = rng() % 60, m = 1 + rng() % 6;
        std::string t, p;
        for (int k = 0; k < n; k++) t += alpha[rng() % alpha.size()];
        for (int k = 0; k < m; k++) p += alpha[rng() % alpha.size()];
        std::vector<int> want = naiveSearch(t, p);
        if (kmpSearch(t, p) == want && rabinKarpSearch(t, p) == want) agree++;
    }
    check(agree == trials, "600 random logs: KMP and Rabin-Karp match the naive oracle",
          std::to_string(agree) + " of " + std::to_string(trials));

    std::string big = randomLog(200000, 400, rng);
    g_matchOps = 0;
    kmpSearch(big, "NPAT");
    check(g_matchOps <= 2LL * 200000, "KMP does at most 2n comparisons on a 200,000-event log",
          std::to_string(g_matchOps) + " comparisons");
    std::vector<SignatureHit> hits = scanLog("OOONPAT", defaultSignatures(), "kmp");
    check(hits[0].where == std::vector<int>({3}) && hits[1].where == std::vector<int>({0}) &&
              riskFromHits(hits, defaultSignatures()) == 75,
          "scanLog finds takeover + OTP brute force, risk 45 + 30 = 75");
}

// ------------------------------------------------------------------ D
static void partD() {
    std::cout << "\n== Part D: fast power ==\n";
    bool ok = true;
    for (long long b : {2LL, 3LL, 131LL, 999999937LL})
        for (long long e : {0LL, 1LL, 2LL, 7LL, 64LL, 1000LL}) {
            long long slow = 1 % 1000000007LL;
            for (long long k = 0; k < e; k++) slow = slow * (b % 1000000007LL) % 1000000007LL;
            if (fastPowerMod(b, e, 1000000007LL) != slow) ok = false;
        }
    check(ok, "fastPowerMod equals repeated multiplication (24 cases)");
    check(fastPowerMod(5, 3, 13) == 8, "5^3 mod 13 = 8");
}

// ------------------------------------------------------------------ E
static void partE() {
    std::cout << "\n== Part E: burst window (maximum subarray) ==\n";
    auto all3 = [](const std::vector<int>& f, long long sum, int from, int to, const std::string& label) {
        Burst a = burstBrute(f), b = burstDivide(f), c = burstKadane(f);
        check(a.sum == sum && b.sum == sum && c.sum == sum && c.from == from && c.to == to, label,
              "sums " + std::to_string(a.sum) + "/" + std::to_string(b.sum) + "/" + std::to_string(c.sum));
    };
    all3({-2, 1, -3, 4, -1, 2, 1, -5, 4}, 6, 3, 6, "textbook example: 6 in hours 3..6");
    all3({-5, -2, -9}, -2, 1, 1, "all hours negative: the least bad single hour");
    all3({7}, 7, 0, 0, "one hour");
    all3({3, 4, 5}, 12, 0, 2, "all positive: the whole day");
    all3({-1, 0, 45, 60, 38, -5}, 143, 2, 4, "burst of 143 in hours 2..4");
    check(burstKadane({}).to < burstKadane({}).from && burstDivide({}).to < 0, "empty input gives an empty window");

    std::mt19937 rng(11);
    int ok = 0, trials = 400;
    for (int i = 0; i < trials; i++) {
        int n = 1 + rng() % 80;
        std::vector<int> f(n);
        for (int& x : f) x = (int)(rng() % 201) - 100;
        Burst a = burstBrute(f), b = burstDivide(f), c = burstKadane(f);
        auto sumOf = [&](const Burst& w) {
            long long s = 0;
            for (int k = w.from; k <= w.to; k++) s += f[k];
            return s;
        };
        if (a.sum == b.sum && b.sum == c.sum && sumOf(a) == a.sum && sumOf(b) == b.sum && sumOf(c) == c.sum) ok++;
    }
    check(ok == trials, "400 random days: all 3 agree and each window really adds up to its sum",
          std::to_string(ok) + " of " + std::to_string(trials));
}

// ------------------------------------------------------------------ F
static void partF() {
    std::cout << "\n== Part F: sorting and binary search ==\n";
    std::mt19937 rng(5);
    int ok = 0, trials = 120;
    for (int i = 0; i < trials; i++) {
        int n = rng() % 300;
        CaseBook b = randomCaseBook(n, 1, 0, rng);
        if (i % 3 == 1)  // many equal risks: ties must be broken the same way
            for (Case& c : b.cases) c.risk = (int)(rng() % 3) * 50;
        std::vector<Case> want = b.cases, m = b.cases, q = b.cases, f = b.cases;
        std::sort(want.begin(), want.end(), comesBefore);  // library sort used ONLY as the oracle
        mergeSort(m);
        quickSort(q, PIVOT_RANDOM);
        quickSort(f, PIVOT_FIRST);
        bool same = true;
        for (int k = 0; k < n; k++)
            same = same && m[k].id == want[k].id && q[k].id == want[k].id && f[k].id == want[k].id;
        int t = (int)(rng() % 101), linear = 0;
        for (const Case& c : want) linear += c.risk >= t;
        if (same && countAtLeastIterative(m, t) == linear && countAtLeastRecursive(m, t) == linear) ok++;
    }
    check(ok == trials, "120 random queues: merge, quick(random), quick(first) = std::sort; binary searches = linear count",
          std::to_string(ok) + " of " + std::to_string(trials));
    std::vector<Case> sorted = randomCaseBook(30000, 1, 0, rng).cases;
    mergeSort(sorted);
    std::vector<Case> again = sorted;
    quickSort(again, PIVOT_FIRST);  // worst case for this pivot rule; must not crash the stack
    bool same = true;
    for (size_t k = 0; k < sorted.size(); k++) same = same && again[k].id == sorted[k].id;
    check(same, "quick sort with first-element pivot survives 30,000 already-sorted cases");
    std::vector<Case> none;
    check(countAtLeastIterative(none, 50) == 0 && countAtLeastRecursive(none, 50) == 0, "binary search on an empty queue");
}

// ------------------------------------------------------------------ G
// Largest number of cases that can be assigned, by trying every option (small inputs only).
static int bruteMaxAssign(const CaseBook& b, int c, std::vector<int>& left) {
    if (c == (int)b.cases.size()) return 0;
    int best = bruteMaxAssign(b, c + 1, left);  // leave case c unassigned
    for (int i = 0; i < (int)b.team.size(); i++)
        if (left[i] > 0 && canHandle(b.team[i], b.cases[c])) {
            left[i]--;
            best = std::max(best, 1 + bruteMaxAssign(b, c + 1, left));
            left[i]++;
        }
    return best;
}

static bool validAssignment(const CaseBook& b, const Assignment& a) {
    std::vector<int> used(b.team.size(), 0);
    for (int c = 0; c < (int)b.cases.size(); c++)
        if (a.owner[c] != -1) {
            if (!canHandle(b.team[a.owner[c]], b.cases[c])) return false;
            used[a.owner[c]]++;
        }
    for (size_t i = 0; i < used.size(); i++)
        if (used[i] > b.team[i].capacity) return false;
    return true;
}

static void partG(const std::string& sampleCases) {
    std::cout << "\n== Part G: investigation desk ==\n";
    CaseBook b;
    std::string err;
    if (loadCaseBook(sampleCases, b, err)) {
        std::vector<Case> q = b.cases;
        mergeSort(q);
        std::vector<int> queue;
        for (const Case& c : q) queue.push_back(c.id);
        Assignment g = greedyAssign(b, queue), m = matchingAssign(b, queue);
        check(g.assigned == 5 && m.assigned == 6, "sample day: greedy assigns 5, matching assigns 6",
              std::to_string(g.assigned) + " / " + std::to_string(m.assigned));
        check(g.owner[1] == -1 && m.owner[1] != -1, "sample day: matching rescues case 1 (fake identity, risk 79)");
        Plan gp = greedyPlan(b.cases, b.budgetHours), kp = knapsackPlan(b.cases, b.budgetHours);
        check(gp.amount == 680 && kp.amount == 750 && kp.hours <= 10,
              "sample day, 10 hours: greedy recovers Rs 680k, knapsack Rs 750k",
              std::to_string(gp.amount) + " / " + std::to_string(kp.amount));
    } else
        check(false, "load " + sampleCases, err);

    std::mt19937 rng(3);
    int okMatch = 0, okKnap = 0, trials = 300;
    for (int i = 0; i < trials; i++) {
        CaseBook r = randomCaseBook(1 + rng() % 8, 1 + rng() % 4, (int)(rng() % 30), rng);
        std::vector<int> queue;
        for (const Case& c : r.cases) queue.push_back(c.id);
        Assignment g = greedyAssign(r, queue), m = matchingAssign(r, queue);
        std::vector<int> left;
        for (const Investigator& inv : r.team) left.push_back(inv.capacity);
        int best = bruteMaxAssign(r, 0, left);
        if (m.assigned == best && g.assigned <= m.assigned && validAssignment(r, m) && validAssignment(r, g)) okMatch++;
        Plan k = knapsackPlan(r.cases, r.budgetHours), bf = bruteForcePlan(r.cases, r.budgetHours);
        if (k.amount == bf.amount && k.hours <= r.budgetHours) okKnap++;
    }
    check(okMatch == trials, "300 random desks: matching = brute-force maximum, greedy never beats it, both valid",
          std::to_string(okMatch) + " of " + std::to_string(trials));
    check(okKnap == trials, "300 random desks: knapsack DP = brute force over all subsets",
          std::to_string(okKnap) + " of " + std::to_string(trials));
    check(knapsackPlan({}, 10).amount == 0 && knapsackPlan(b.cases, 0).chosen.empty(), "knapsack with no cases / no hours");
}

// ------------------------------------------------------------------ H
static bool validTrail(const Network& g, const std::vector<int>& path, long long minutes) {
    long long sum = 0;
    for (size_t i = 0; i + 1 < path.size(); i++) {
        long long best = INF;
        for (const Transfer& t : g.out[path[i]])
            if (t.to == path[i + 1]) best = std::min(best, (long long)t.minutes);
        if (best == INF) return false;
        sum += best;
    }
    return sum == minutes;
}

static void partH() {
    std::cout << "\n== Part H: random networks, all algorithms agree ==\n";
    std::mt19937 rng(2024);
    int ok = 0, trials = 150;
    for (int i = 0; i < trials; i++) {
        int n = 1 + rng() % 120;
        Network g = randomNetwork(n, n + rng() % (3 * n + 1), 1 + rng() % 6, rng);
        g.victim = (int)(rng() % n);
        std::vector<long long> d[4];
        std::vector<int> p[4];
        const char* keys[4] = {"array", "heap", "bellman", "floyd"};
        bool good = true;
        for (int a = 0; a < 4; a++) {
            std::string err;
            computeTrail(g, g.victim, keys[a], d[a], p[a], err);
            if (d[a] != d[0]) good = false;
            for (int v = 0; v < n && good; v++)
                if (d[a][v] < INF && !validTrail(g, buildPath(p[a], v), d[a][v])) good = false;
            if (chooseCashout(g, d[a]) != chooseCashout(g, d[0])) good = false;
        }
        if (good) ok++;
    }
    check(ok == trials, "150 random networks: same times, same cash-out, every trail is real and adds up",
          std::to_string(ok) + " of " + std::to_string(trials));
}

// ------------------------------------------------------------------ I
static void partI() {
    std::cout << "\n== Part I: stress ==\n";
    std::mt19937 rng(9);
    Network g = randomNetwork(100000, 400000, 20, rng);
    std::vector<long long> d;
    std::vector<int> p;
    auto t0 = std::chrono::steady_clock::now();
    dijkstraHeap(g, 0, d, p);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    int c = chooseCashout(g, d);
    check(c != -1 && ms < 1000, "100,000 accounts, 400,000 transfers: heap Dijkstra under 1 second",
          std::to_string(ms) + " ms");
    std::vector<long long> d2;
    bellmanFord(g, 0, d2, p);
    check(d2 == d, "Bellman-Ford agrees with heap Dijkstra on the 100,000-account network");
    std::string big = randomLog(2000000, 4000, rng);
    t0 = std::chrono::steady_clock::now();
    std::vector<int> hits = kmpSearch(big, "NPAT");
    ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    check(!hits.empty() && ms < 1000, "KMP scans a 2,000,000-event log in under 1 second", std::to_string(ms) + " ms");
}

int main(int argc, char** argv) {
    std::string dir = argc >= 2 ? argv[1] : "tests/cases";
    std::string root = fs::path(dir).parent_path().parent_path().string();
    std::string sample = (root.empty() ? std::string("") : root + "/") + "data/scenarios/cases_today.txt";
    partA(dir);
    partB();
    partC();
    partD();
    partE();
    partF();
    partG(sample);
    partH();
    partI();
    std::cout << "\n" << g_pass << " / " << g_total << " tests passed\n";
    return g_pass == g_total ? 0 : 1;
}
