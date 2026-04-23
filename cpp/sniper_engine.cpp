/**
 * XAUUSD Sniper System V.03 — C++ Engine
 * KhanSaab © 2026
 *
 * High-performance live gold trading analysis.
 * Fetches real price via libcurl, computes all indicators in real-time,
 * detects regimes, fires signals, sends WhatsApp alerts.
 *
 * Compile:
 *   g++ -std=c++17 -O2 -o sniper sniper_engine.cpp -lcurl -ljsoncpp
 *   (Install: sudo apt install libcurl4-openssl-dev libjsoncpp-dev)
 *
 * macOS:
 *   brew install curl jsoncpp
 *   g++ -std=c++17 -O2 -o sniper sniper_engine.cpp -lcurl -ljsoncpp
 *
 * Run:
 *   WA_NUMBER=+27712345678 WA_API_KEY=123456 ./sniper
 */

#include <iostream>
#include <iomanip>
#include <vector>
#include <deque>
#include <string>
#include <sstream>
#include <algorithm>
#include <numeric>
#include <cmath>
#include <chrono>
#include <thread>
#include <ctime>
#include <cstdlib>
#include <curl/curl.h>
#include <json/json.h>

// ─────────────────────────────────────────────
// CONFIG
// ─────────────────────────────────────────────
const std::string GOLD_API_URL   = "https://api.gold-api.com/price/XAU";
const std::string CALLMEBOT_URL  = "https://api.callmebot.com/whatsapp.php";
const int    REFRESH_MS    = 5000;
const int    MAX_HISTORY   = 200;
const double ATR_MULT      = 1.5;
const int    MIN_CONF      = 5;

// ─────────────────────────────────────────────
// TERMINAL COLORS
// ─────────────────────────────────────────────
#define RESET   "\033[0m"
#define BOLD    "\033[1m"
#define GREEN   "\033[92m"
#define RED     "\033[91m"
#define GOLD_C  "\033[93m"
#define CYAN    "\033[96m"
#define GRAY    "\033[90m"
#define BLUE    "\033[94m"

// ─────────────────────────────────────────────
// DATA STRUCTURES
// ─────────────────────────────────────────────
struct Tick {
    double price;
    double bid;
    double ask;
    long   ts;
};

struct TradeSetup {
    int    direction;  // 1=BUY, -1=SELL
    double entry, sl, tp1, tp2, tp3, tp4, tp5, risk;
    std::string signal_type;
};

struct AnalysisResult {
    double price, bid, ask;
    double ema9, ema21, ema50, ema200, vwap;
    double rsi, macd_line, macd_sig, adx, atr;
    int    bull_conf, bear_conf;
    double bull_pct, bear_pct;
    std::string bias, regime, signal, signal_type;
    std::string liq_sweep, bos, choch, fvg;
    bool   near_fib, scale_up, scale_down, in_session;
    std::string session_name;
    bool   has_setup;
    TradeSetup setup;
};

// ─────────────────────────────────────────────
// HTTP FETCH (libcurl)
// ─────────────────────────────────────────────
static size_t curlWriteCb(void* ptr, size_t size, size_t nmemb, std::string* data) {
    data->append((char*)ptr, size * nmemb);
    return size * nmemb;
}

std::string httpGet(const std::string& url) {
    CURL* curl = curl_easy_init();
    std::string response;
    if (!curl) return "";
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "XAUSDSniper/3.0");
    CURLcode res = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    return (res == CURLE_OK) ? response : "";
}

std::string httpGetUrl(const std::string& url) {
    return httpGet(url);
}

// ─────────────────────────────────────────────
// INDICATORS
// ─────────────────────────────────────────────
double calcEMA(const std::vector<double>& prices, int period) {
    if (prices.empty()) return 0.0;
    int p = std::min(period, (int)prices.size());
    double k = 2.0 / (p + 1);
    double ema = prices[0];
    for (size_t i = 1; i < prices.size(); ++i)
        ema = prices[i] * k + ema * (1.0 - k);
    return ema;
}

double calcRSI(const std::vector<double>& prices, int period = 14) {
    int n = (int)prices.size();
    if (n < period + 1) return 50.0;
    
    std::vector<double> gains, losses;
    for (int i = 1; i < n; ++i) {
        double d = prices[i] - prices[i-1];
        gains.push_back(d > 0 ? d : 0);
        losses.push_back(d < 0 ? -d : 0);
    }
    
    double avgGain = 0, avgLoss = 0;
    for (int i = 0; i < period; ++i) {
        avgGain += gains[i];
        avgLoss += losses[i];
    }
    avgGain /= period;
    avgLoss /= period;
    
    for (int i = period; i < (int)gains.size(); ++i) {
        avgGain = (avgGain * (period - 1) + gains[i]) / period;
        avgLoss = (avgLoss * (period - 1) + losses[i]) / period;
    }
    
    if (avgLoss < 1e-9) return 100.0;
    return 100.0 - (100.0 / (1.0 + avgGain / avgLoss));
}

std::tuple<double, double, double> calcMACD(const std::vector<double>& prices) {
    if (prices.size() < 26) return {0.0, 0.0, 0.0};
    
    std::vector<double> macdLineHist;
    for (size_t i = 26; i <= prices.size(); ++i) {
        std::vector<double> slice(prices.begin(), prices.begin() + i);
        double fast = calcEMA(slice, 12);
        double slow = calcEMA(slice, 26);
        macdLineHist.push_back(fast - slow);
    }
    
    double line = macdLineHist.back();
    double sig  = calcEMA(macdLineHist, 9);
    return {line, sig, line - sig};
}

double calcVWAP(const std::deque<Tick>& ticks) {
    if (ticks.empty()) return 0.0;
    double sumPV = 0, sumW = 0;
    int w = 1;
    for (const auto& t : ticks) {
        sumPV += t.price * w;
        sumW  += w++;
    }
    return sumPV / sumW;
}

double calcATR(const std::vector<double>& prices, int period = 14) {
    int n = (int)prices.size();
    if (n < 2) return 5.0;
    period = std::min(period, n - 1);
    double sum = 0;
    for (int i = 1; i <= period; ++i)
        sum += std::abs(prices[n - i] - prices[n - i - 1]);
    return sum / period;
}

double estimateADX(const std::vector<double>& prices, int period = 14) {
    int n = (int)prices.size();
    if (n < period) return 20.0;
    auto beg = prices.end() - period;
    double hi  = *std::max_element(beg, prices.end());
    double lo  = *std::min_element(beg, prices.end());
    double avg = std::accumulate(beg, prices.end(), 0.0) / period;
    if (avg < 1e-9) return 20.0;
    return std::min(60.0, std::max(10.0, (hi - lo) / avg * 1000.0));
}

// ─────────────────────────────────────────────
// SESSION CHECK
// ─────────────────────────────────────────────
std::pair<bool, std::string> getSession() {
    time_t now = time(nullptr);
    struct tm* utc = gmtime(&now);
    int h = utc->tm_hour;
    bool in_ny = (h >= 12 && h < 21);
    bool in_ld = (h >= 7  && h < 16);
    bool in_as = (h >= 23 || h < 8);
    if (in_ny && in_ld) return {true,  "LONDON/NY KILLZONE"};
    if (in_ny)          return {true,  "NEW YORK"};
    if (in_ld)          return {true,  "LONDON"};
    if (in_as)          return {false, "ASIAN"};
    return {false, "OFF SESSION"};
}

// ─────────────────────────────────────────────
// MAIN ANALYSIS ENGINE
// ─────────────────────────────────────────────
AnalysisResult analyze(const std::deque<Tick>& ticks, int lastSignalDir) {
    AnalysisResult r{};
    r.has_setup = false;

    if (ticks.size() < 5) return r;

    std::vector<double> prices;
    prices.reserve(ticks.size());
    for (auto& t : ticks) prices.push_back(t.price);

    int n = (int)prices.size();
    r.price = ticks.back().price;
    r.bid   = ticks.back().bid;
    r.ask   = ticks.back().ask;

    r.ema9   = calcEMA(prices, 9);
    r.ema21  = calcEMA(prices, 21);
    r.ema50  = calcEMA(prices, std::min(50,  n));
    r.ema200 = calcEMA(prices, std::min(200, n));
    r.vwap   = calcVWAP(ticks);
    r.rsi    = calcRSI(prices, 14);
    auto [ml, ms, mh] = calcMACD(prices);
    r.macd_line = ml;
    r.macd_sig  = ms;
    r.adx   = estimateADX(prices, 14);
    r.atr   = calcATR(prices, 14);

    int p14 = std::min(14, n);
    auto hi14 = *std::max_element(prices.end() - p14, prices.end());
    auto lo14 = *std::min_element(prices.end() - p14, prices.end());

    // EMA cross detection
    std::vector<double> prevPrices(prices.begin(), prices.end() - 1);
    double prevEMA9  = prevPrices.size() > 1 ? calcEMA(prevPrices, std::min(9,  (int)prevPrices.size())) : r.ema9;
    double prevEMA21 = prevPrices.size() > 1 ? calcEMA(prevPrices, std::min(21, (int)prevPrices.size())) : r.ema21;
    bool emaCrossUp   = r.ema9 > r.ema21 && prevEMA9 <= prevEMA21;
    bool emaCrossDown = r.ema9 < r.ema21 && prevEMA9 >= prevEMA21;

    bool volHigh = std::abs(r.price - r.vwap) > r.atr * 0.3;

    // Confluence
    r.bull_conf = 0;
    r.bull_conf += (r.price > r.vwap   ? 1 : 0);
    r.bull_conf += (r.rsi > 50         ? 1 : 0);
    r.bull_conf += (r.macd_line > r.macd_sig ? 1 : 0);
    r.bull_conf += (r.ema9 > r.ema21   ? 1 : 0);
    r.bull_conf += (r.price > r.ema50  ? 1 : 0);
    r.bull_conf += (r.price > r.ema200 ? 1 : 0);
    r.bull_conf += (r.adx > 20 && r.ema9 > r.ema21 ? 1 : 0);
    r.bull_conf += (volHigh            ? 1 : 0);
    r.bull_conf += (r.ema9 > r.ema21 && r.ema21 > r.ema50 ? 1 : 0);
    auto [inKZ, sessName] = getSession();
    r.bull_conf += (inKZ               ? 1 : 0);
    r.bear_conf  = 10 - r.bull_conf;
    r.bull_pct   = (double)r.bull_conf / 10.0 * 100.0;
    r.bear_pct   = 100.0 - r.bull_pct;
    r.in_session  = inKZ;
    r.session_name = sessName;

    double diff = r.bull_pct - r.bear_pct;
    if      (diff >= 40)  r.bias = "STRONG BULL";
    else if (diff <= -40) r.bias = "STRONG BEAR";
    else if (diff > 0)    r.bias = "MILD BULL";
    else if (diff < 0)    r.bias = "MILD BEAR";
    else                  r.bias = "NEUTRAL";

    // Regime
    bool isBullTrend = r.ema9 > r.ema21 && r.ema21 > r.ema50 && r.price > r.ema50;
    bool isBearTrend = r.ema9 < r.ema21 && r.ema21 < r.ema50 && r.price < r.ema50;
    bool isRange     = r.adx < 22 && std::abs(r.price - r.vwap) < r.atr;
    bool isBullBreak = r.price > hi14 * 1.0001 && volHigh;
    bool isBearBreak = r.price < lo14 * 0.9999 && volHigh;

    if      (isBullBreak) r.regime = "BULL BREAKOUT";
    else if (isBearBreak) r.regime = "BEAR BREAKOUT";
    else if (isBullTrend) r.regime = "BULL TREND";
    else if (isBearTrend) r.regime = "BEAR TREND";
    else if (isRange)     r.regime = "RANGE";
    else                  r.regime = "NEUTRAL";

    // SMC
    auto isPivotHigh = [](const std::vector<double>& p, int i) {
        if (i < 2 || i >= (int)p.size() - 1) return false;
        return p[i] > p[i-1] && p[i] > p[i-2] && p[i] >= p[i+1];
    };
    auto isPivotLow = [](const std::vector<double>& p, int i) {
        if (i < 2 || i >= (int)p.size() - 1) return false;
        return p[i] < p[i-1] && p[i] < p[i-2] && p[i] <= p[i+1];
    };
    double lastPH = 0, lastPL = 0;
    for (int i = 2; i < n - 1; ++i) {
        if (isPivotHigh(prices, i)) lastPH = prices[i];
        if (isPivotLow(prices, i))  lastPL = prices[i];
    }

    int p20 = std::min(20, n);
    auto hi20 = *std::max_element(prices.end() - p20, prices.end());
    auto lo20 = *std::min_element(prices.end() - p20, prices.end());
    bool liqBull = n >= 2 && r.price < lo20 * 1.0002 && prices[n-1] > prices[n-2];
    bool liqBear = n >= 2 && r.price > hi20 * 0.9998 && prices[n-1] < prices[n-2];
    bool bullBOS = r.price > hi20 && (n >= 2 && prices[n-2] <= hi20);
    bool bearBOS = r.price < lo20 && (n >= 2 && prices[n-2] >= lo20);
    bool bullFVG = n >= 3 && prices[n-1] > prices[n-3] * 1.001;
    bool bearFVG = n >= 3 && prices[n-1] < prices[n-3] * 0.999;

    r.liq_sweep = liqBull ? "BULL" : (liqBear ? "BEAR" : "—");
    r.bos       = bullBOS ? "BULL" : (bearBOS ? "BEAR" : "—");
    r.choch     = (isBearTrend && lastPH > 0 && r.price > lastPH) ? "BULL" : ((isBullTrend && lastPL > 0 && r.price < lastPL) ? "BEAR" : "—");
    r.fvg       = bullFVG ? "BULL FVG" : (bearFVG ? "BEAR FVG" : "—");

    double dayHi = *std::max_element(prices.begin(), prices.end());
    double dayLo = *std::min_element(prices.begin(), prices.end());
    double fib618 = dayHi - (dayHi - dayLo) * 0.618;
    double fib500 = dayHi - (dayHi - dayLo) * 0.500;
    r.near_fib = (std::abs(r.price - fib618) < r.atr * 0.4 ||
                  std::abs(r.price - fib500) < r.atr * 0.4);

    // Signals
    bool buyCond  = (emaCrossUp  || bullBOS || liqBull) && r.bull_conf >= MIN_CONF && inKZ;
    bool sellCond = (emaCrossDown || bearBOS || liqBear) && r.bear_conf >= MIN_CONF && inKZ;

    r.signal = "WAIT";
    r.signal_type = "";
    if (buyCond  && lastSignalDir <= 0) {
        r.signal = "BUY";
        r.signal_type = emaCrossUp ? "EMA_CROSS" : (bullBOS ? "BOS" : "LIQ_SWEEP");
    } else if (sellCond && lastSignalDir >= 0) {
        r.signal = "SELL";
        r.signal_type = emaCrossDown ? "EMA_CROSS" : (bearBOS ? "BOS" : "LIQ_SWEEP");
    }

    r.scale_up   = lastSignalDir == 1  && r.bull_conf >= 7 && inKZ &&
                   r.price <= r.ema9 * 1.002 && r.price >= r.ema21 * 0.998;
    r.scale_down = lastSignalDir == -1 && r.bear_conf >= 7 && inKZ &&
                   r.price >= r.ema9 * 0.998 && r.price <= r.ema21 * 1.002;

    // Trade setup
    if (r.signal != "WAIT") {
        int dir      = (r.signal == "BUY") ? 1 : -1;
        double risk  = r.atr * ATR_MULT;
        double sl    = r.price - risk * dir;
        r.setup      = TradeSetup{
            .direction   = dir,
            .entry       = r.price,
            .sl          = sl,
            .tp1         = r.price + risk * 1 * dir,
            .tp2         = r.price + risk * 2 * dir,
            .tp3         = r.price + risk * 3 * dir,
            .tp4         = r.price + risk * 4 * dir,
            .tp5         = r.price + risk * 5 * dir,
            .risk        = risk,
            .signal_type = r.signal_type
        };
        r.has_setup = true;
    }

    return r;
}

// ─────────────────────────────────────────────
// WHATSAPP ALERT
// ─────────────────────────────────────────────
void sendWhatsApp(const std::string& number, const std::string& key, const std::string& msg) {
    if (number.empty() || key.empty()) return;
    char* enc = curl_easy_escape(nullptr, msg.c_str(), (int)msg.size());
    std::string url = CALLMEBOT_URL + "?phone=" + number + "&text=" + enc + "&apikey=" + key;
    curl_free(enc);
    std::string resp = httpGet(url);
    std::cout << CYAN << "  [WA] Alert sent\n" << RESET;
}

std::string buildAlert(const AnalysisResult& r) {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(2);
    ss << "⚡ XAUUSD SNIPER " << r.signal << " [" << r.signal_type << "]\n";
    if (r.has_setup) {
        ss << "Entry: " << r.setup.entry << "\n";
        ss << "SL:    " << r.setup.sl    << "\n";
        ss << "TP1: " << r.setup.tp1 << " | TP2: " << r.setup.tp2 << " | TP3: " << r.setup.tp3 << "\n";
        ss << "Risk:  " << r.setup.risk  << " pts\n";
    }
    ss << "Conf:  " << r.bull_conf << "/10 (" << r.bull_pct << "% BULL)\n";
    ss << "Bias:  " << r.bias  << "\n";
    ss << "Regime: " << r.regime << "\n";
    ss << "Session: " << r.session_name << "\n";
    ss << "KhanSaab Sniper V.03 — C++ Engine";
    return ss.str();
}

// ─────────────────────────────────────────────
// DASHBOARD DISPLAY
// ─────────────────────────────────────────────
void printDashboard(const AnalysisResult& r, int tick) {
    time_t now = time(nullptr);
    char tbuf[32];
    strftime(tbuf, sizeof(tbuf), "%H:%M:%S", gmtime(&now));

    std::cout << "\033[2J\033[H";  // clear screen
    std::cout << std::fixed << std::setprecision(2);

    auto sep = []{ std::cout << GOLD_C "  ════════════════════════════════════════════════════════\n" RESET; };
    sep();
    std::cout << GOLD_C BOLD "  ⚡ XAUUSD SNIPER V.03 — KHANSAAB  [C++ ENGINE]\n" RESET;
    std::cout << GRAY "  " << tbuf << " UTC  ·  Tick #" << tick << "\n" RESET;
    sep();

    auto priceCol = (r.price >= r.bid) ? GREEN : RED;
    std::cout << "\n" << priceCol << "  XAU/USD  " << r.price << RESET;
    std::cout << GRAY << "   Bid: " << r.bid << "  Ask: " << r.ask << "\n\n" RESET;

    auto regCol = (r.regime.find("BULL") != std::string::npos) ? GREEN :
                  (r.regime.find("BEAR") != std::string::npos) ? RED : GOLD_C;
    std::cout << regCol  << "  Regime : " << std::left << std::setw(26) << r.regime << RESET;
    auto biasCol = (r.bias.find("BULL") != std::string::npos) ? GREEN : RED;
    std::cout << biasCol << "  Bias: " << r.bias << "\n" RESET;
    std::cout << (r.in_session ? CYAN : GRAY) << "  Session: " << r.session_name << "\n\n" RESET;

    // Score bars
    int bullBars = (int)(r.bull_pct / 5);
    int bearBars = (int)(r.bear_pct / 5);
    std::string bull_bar(bullBars, '#'), bull_empty(20-bullBars, '.');
    std::string bear_bar(bearBars, '#'), bear_empty(20-bearBars, '.');
    std::cout << GREEN << "  BULL " << std::setw(3) << (int)r.bull_pct << "%  [" << bull_bar << bear_empty << "]\n" RESET;
    std::cout << RED   << "  BEAR " << std::setw(3) << (int)r.bear_pct << "%  [" << bear_bar << bear_empty << "]\n\n" RESET;

    // Indicators
    auto ind = [](const std::string& name, const std::string& val, bool bull) {
        std::cout << (bull ? GREEN : RED) << "  " << std::left << std::setw(14) << name << val << "\n" RESET;
    };
    ind("EMA 9/21",  (r.ema9 > r.ema21 ? "BULL" : "BEAR"), r.ema9 > r.ema21);
    ind("RSI 14",    std::to_string((int)r.rsi), r.rsi > 50);
    ind("MACD",      (r.macd_line > r.macd_sig ? "BULL" : "BEAR"), r.macd_line > r.macd_sig);
    std::cout << (r.adx > 25 ? GREEN : GRAY) << "  " << std::setw(14) << "ADX" << std::to_string((int)r.adx) << "\n" RESET;
    ind("VWAP",      (r.price > r.vwap ? "ABOVE" : "BELOW"), r.price > r.vwap);

    std::cout << "\n" GOLD_C "  ── SMC / ICT ──\n" RESET;
    auto smcCol = [](const std::string& v) -> const char* {
        if (v.find("BULL") != std::string::npos) return GREEN;
        if (v.find("BEAR") != std::string::npos) return RED;
        return GRAY;
    };
    std::cout << smcCol(r.liq_sweep) << "  Liq Sweep : " << r.liq_sweep << "\n" RESET;
    std::cout << smcCol(r.bos)       << "  BOS       : " << r.bos       << "\n" RESET;
    std::cout << smcCol(r.choch)     << "  CHoCH     : " << r.choch     << "\n" RESET;
    std::cout << smcCol(r.fvg)       << "  FVG       : " << r.fvg       << "\n" RESET;
    std::cout << (r.near_fib ? GOLD_C : GRAY) << "  Near Fib  : " << (r.near_fib ? "YES" : "NO") << "\n\n" RESET;

    // Signal
    sep();
    const char* sigCol = (r.signal == "BUY") ? GREEN : (r.signal == "SELL") ? RED : GRAY;
    std::cout << sigCol << BOLD << "  SIGNAL: " << r.signal;
    if (!r.signal_type.empty()) std::cout << "  [" << r.signal_type << "]";
    std::cout << "\n" RESET;

    if (r.has_setup) {
        const auto& s = r.setup;
        std::cout << CYAN  << "  Entry : " << s.entry << "\n" RESET;
        std::cout << RED   << "  SL    : " << s.sl    << "\n" RESET;
        std::cout << GREEN << "  TP1: " << s.tp1 << "  TP2: " << s.tp2 << "  TP3: " << s.tp3 << "\n" RESET;
        std::cout << GREEN << "  TP4: " << s.tp4 << "  TP5: " << s.tp5 << "\n" RESET;
        std::cout << GOLD_C << "  Risk  : " << s.risk << " pts\n" RESET;
    }

    if (r.scale_up)   std::cout << CYAN << "  △ SCALE UP SIGNAL — ADD TO POSITION\n" RESET;
    if (r.scale_down) std::cout << CYAN << "  ▽ SCALE DOWN SIGNAL — ADD TO POSITION\n" RESET;

    sep();
    std::cout << GRAY "  Refreshes every 5s  ·  Ctrl+C to stop\n" RESET;
}

// ─────────────────────────────────────────────
// MAIN LOOP
// ─────────────────────────────────────────────
int main() {
    curl_global_init(CURL_GLOBAL_ALL);

    const char* wa_number = std::getenv("WA_NUMBER");
    const char* wa_key    = std::getenv("WA_API_KEY");
    std::string waNum = wa_number ? wa_number : "";
    std::string waKey = wa_key    ? wa_key    : "";

    std::cout << GOLD_C "\n  ⚡ Starting XAUUSD Sniper C++ Engine...\n\n" RESET;

    std::deque<Tick> ticks;
    int lastSignalDir = 0;
    int tickNum = 0;

    while (true) {
        std::string body = httpGet(GOLD_API_URL);
        if (!body.empty()) {
            Json::Value root;
            Json::CharReaderBuilder rdr;
            std::string errs;
            std::istringstream ss(body);
            if (Json::parseFromStream(rdr, ss, &root, &errs)) {
                double price = root.get("price", 0.0).asDouble();
                double bid   = root.get("bid",   price - 0.15).asDouble();
                double ask   = root.get("ask",   price + 0.15).asDouble();
                if (price > 0) {
                    Tick t{price, bid, ask, (long)time(nullptr)};
                    ticks.push_back(t);
                    if ((int)ticks.size() > MAX_HISTORY) ticks.pop_front();
                    tickNum++;

                    AnalysisResult result = analyze(ticks, lastSignalDir);
                    printDashboard(result, tickNum);

                    if (result.signal != "WAIT") {
                        lastSignalDir = (result.signal == "BUY") ? 1 : -1;
                        std::string alert = buildAlert(result);
                        if (!waNum.empty() && !waKey.empty()) {
                            sendWhatsApp(waNum, waKey, alert);
                        }
                    }
                }
            } else {
                std::cout << RED "  JSON parse error: " << errs << "\n" RESET;
            }
        } else {
            std::cout << RED "  API fetch failed — retrying...\n" RESET;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(REFRESH_MS));
    }

    curl_global_cleanup();
    return 0;
}
