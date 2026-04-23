# ⚡ XAUUSD Sniper System V.03 — KhanSaab
## Full Multi-Language Live Trading Engine

All engines connect to the same **real live XAUUSD price** (gold-api.com, free, no key needed),
compute identical indicator logic, and fire the same signals + WhatsApp alerts.
Pick whichever language suits your machine or server.

---

## WHAT EVERY ENGINE DOES

- Fetches **real live XAUUSD spot price** every 5 seconds
- Computes: EMA 9/21/50/200, VWAP, RSI, MACD, ADX, ATR — all from real ticks
- Detects **6 market regimes**: Bull Trend, Bear Trend, Range, Bull/Bear Breakout, Expansion
- **SMC/ICT**: Liquidity Sweeps, BOS, CHoCH, Fair Value Gaps, Order Blocks
- **10-point confluence scoring** system
- **Scaling signals**: fires when TP1 hit + EMA9 retest + confluence ≥ 7
- **5 TP levels + SL** calculated from live ATR × 1.5
- **Session detection**: London, NY, Asian, Killzone
- **WhatsApp alerts** on every BUY/SELL signal via CallMeBot (free)
- Colored terminal dashboard, updates live

---

## QUICK START — CHOOSE YOUR ENGINE

### 🐍 Python (Easiest)
```bash
cd python
pip install aiohttp
# Optional WhatsApp:
export WA_NUMBER=+27712345678
export WA_API_KEY=123456
python sniper_engine.py
```

### 🟨 Node.js (Fast setup)
```bash
cd node
npm install axios
export WA_NUMBER=+27712345678
export WA_API_KEY=123456
node sniper_engine.js
```

### ⚡ C++ (Maximum speed)
```bash
cd cpp
# Ubuntu/Debian:
sudo apt install libcurl4-openssl-dev libjsoncpp-dev g++
g++ -std=c++17 -O2 -o sniper sniper_engine.cpp -lcurl -ljsoncpp

# macOS:
brew install curl jsoncpp
g++ -std=c++17 -O2 -o sniper sniper_engine.cpp -lcurl -ljsoncpp

export WA_NUMBER=+27712345678
export WA_API_KEY=123456
./sniper
```

### 🦀 Rust (Fastest, most reliable)
```bash
cd rust
# Install Rust if needed: https://rustup.rs
cargo build --release
export WA_NUMBER=+27712345678
export WA_API_KEY=123456
./target/release/sniper
```

---

## WHATSAPP ALERTS (Free)

1. Open WhatsApp and send a message to **+34 644 96 83 12**
2. Message text: `I allow callmebot to send me messages`
3. You'll receive your free API key within 1 minute
4. Set `WA_NUMBER` = your number (with country code, e.g. `+27712345678`)
5. Set `WA_API_KEY` = the key you received
6. Every BUY/SELL signal sends you a message like:

```
⚡ XAUUSD SNIPER BUY [EMA_CROSS]
Entry: 3285.40
SL:    3273.12
TP1: 3297.68 | TP2: 3309.96 | TP3: 3322.24
Risk:  12.28 pts
Conf:  7/10 (70% BULL)
Bias:  STRONG BULL
Regime: BULL TREND
Session: LONDON/NY KILLZONE
KhanSaab Sniper V.03
```

---

## SIGNAL LOGIC

| Signal Type   | Trigger Conditions                                      |
|---------------|---------------------------------------------------------|
| EMA_CROSS     | EMA9 crosses above/below EMA21 + confluence ≥ 5        |
| BOS           | Break of Structure above 20-bar swing high/low          |
| LIQ_SWEEP     | Liquidity sweep below swing low then closes back up     |
| BREAKOUT      | Price breaks 14-bar range with volume expansion        |

Scale signal fires when:
- Previous signal hit TP1
- Price retraces to EMA9 zone (within 0.2%)
- Confluence ≥ 7/10
- Active session (London or New York)

---

## TradingView Pine Script

Use `XAUUSD_Sniper_System_INDICATOR.pine` on TradingView for charting.
Use `XAUUSD_Sniper_System_STRATEGY.pine` for backtesting.

To wire TradingView alerts → WhatsApp:
1. Add the indicator to your chart
2. Right-click → Add Alert → select "SNIPER BUY" or "SNIPER SELL"
3. Set notification type to Webhook
4. Webhook URL: `https://api.callmebot.com/whatsapp.php?phone=YOUR_NUMBER&text={{strategy.order.comment}}&apikey=YOUR_KEY`

---

## FILE STRUCTURE

```
sniper/
├── python/
│   ├── sniper_engine.py      ← Python async engine
│   └── requirements.txt
├── cpp/
│   └── sniper_engine.cpp     ← C++ high-performance engine
├── rust/
│   ├── Cargo.toml
│   └── src/main.rs           ← Rust async engine (fastest)
├── node/
│   └── sniper_engine.js      ← Node.js engine
├── XAUUSD_Sniper_System_INDICATOR.pine   ← TradingView indicator
├── XAUUSD_Sniper_System_STRATEGY.pine    ← TradingView strategy
└── XAUUSD_Sniper_LIVE_Dashboard.html     ← Browser dashboard
```

---

## RISK DISCLAIMER

This system is for educational and analytical purposes.
Trading gold involves substantial risk. Always use proper risk management.
Never risk more than 1-2% of your account per trade.
Past performance does not guarantee future results.

KhanSaab Sniper System V.03 © 2026
