"""
XAUUSD Sniper System V.04 — Python Engine
MAEX © 2026
Live market analysis: fetches real XAUUSD price, computes all indicators,
detects regimes, fires signals, sends WhatsApp alerts.
"""

import asyncio
import aiohttp
import json
import math
import time
import os
import sys
from dataclasses import dataclass, field
from typing import Optional
from datetime import datetime, timezone
from collections import deque

# ─────────────────────────────────────────────
# CONFIG
# ─────────────────────────────────────────────
GOLD_API      = "https://api.gold-api.com/price/XAU"
CALLMEBOT_URL = "https://api.callmebot.com/whatsapp.php"

def get_config():
    return os.getenv("WA_NUMBER", ""), os.getenv("WA_API_KEY", "")

REFRESH_SEC   = 5                                  # poll interval
ATR_MULT      = 1.5
MIN_CONFLUENCE = 4  # RELAXED: Require 4/7 score for High-Probability alerts (from 5)
MAX_ALERTS_PER_PERIOD = 40
PERIOD_MINUTES = 240

# ─────────────────────────────────────────────
# DATA STRUCTURES
# ─────────────────────────────────────────────
@dataclass
class Tick:
    price: float
    bid:   float
    ask:   float
    volume: float = 0.0 # Placeholder
    ts:    float = field(default_factory=time.time)

@dataclass
class TradeSetup:
    direction: int        # 1=BUY, -1=SELL
    entry:     float
    sl:        float
    tp1:       float
    tp2:       float
    tp3:       float
    tp4:       float
    tp5:       float
    risk:      float
    signal_type: str = ""

@dataclass
class AnalysisResult:
    price:       float
    bid:         float
    ask:         float
    ema9:        float
    ema21:       float
    ema50:       float
    ema200:      float
    vwap:        float
    rsi:         float
    rsi5m:       float     # Simulating 5m RSI
    macd_line:   float
    macd_sig:    float
    adx:         float
    atr:         float
    bull_score:  int       # V.02 score (out of 7)
    bear_score:  int       # V.02 score (out of 7)
    bull_pct:    float
    bear_pct:    float
    bias:        str
    regime:      str
    signal:      str       # BUY / SELL / WAIT
    signal_type: str       # EMA_CROSS / BOS / LIQ_SWEEP / BREAKOUT
    liq_sweep:   str       # BULL / BEAR / -
    bos:         str
    choch:       str
    fvg:         str
    near_fib:    bool
    scale_up:    bool
    scale_down:  bool
    in_session:  bool
    session_name: str
    vol_status:  str       # HIGH / LOW
    alert_status: str = "" # Status of the WhatsApp alert
    setup:       Optional[TradeSetup] = None

# ─────────────────────────────────────────────
# INDICATOR CALCULATIONS
# ─────────────────────────────────────────────
def calc_ema(prices: list[float], period: int) -> float:
    if not prices:
        return 0.0
    p = min(period, len(prices))
    k = 2 / (p + 1)
    ema = prices[0]
    for price in prices[1:]:
        ema = price * k + ema * (1 - k)
    return ema

def calc_rsi(prices: list[float], period: int = 14) -> float:
    if len(prices) < period + 1:
        return 50.0
    
    deltas = [prices[i] - prices[i-1] for i in range(1, len(prices))]
    gains = [d if d > 0 else 0 for d in deltas]
    losses = [-d if d < 0 else 0 for d in deltas]
    
    # First average
    avg_gain = sum(gains[:period]) / period
    avg_loss = sum(losses[:period]) / period
    
    # Smoothed averages (Wilder's)
    for i in range(period, len(gains)):
        avg_gain = (avg_gain * (period - 1) + gains[i]) / period
        avg_loss = (avg_loss * (period - 1) + losses[i]) / period
        
    if avg_loss == 0:
        return 100.0
    rs = avg_gain / avg_loss
    return 100 - (100 / (1 + rs))

def calc_macd(prices: list[float]) -> tuple[float, float, float]:
    if len(prices) < 26:
        return 0.0, 0.0, 0.0
    
    # Calculate MACD line history
    macd_line_hist = []
    for i in range(26, len(prices) + 1):
        p_slice = prices[:i]
        fast = calc_ema(p_slice, 12)
        slow = calc_ema(p_slice, 26)
        macd_line_hist.append(fast - slow)
    
    macd_line = macd_line_hist[-1]
    # Signal line is EMA 9 of MACD line
    macd_sig = calc_ema(macd_line_hist, 9)
    macd_hist = macd_line - macd_sig
    return macd_line, macd_sig, macd_hist

def calc_vwap(ticks: list[Tick]) -> float:
    if not ticks:
        return 0.0
    w = list(range(1, len(ticks) + 1))
    total_w = sum(w)
    return sum(t.price * wt for t, wt in zip(ticks, w)) / total_w

def calc_atr(prices: list[float], period: int = 14) -> float:
    if len(prices) < 2:
        return 5.0
    n = min(period, len(prices))
    trs = [abs(prices[-i] - prices[-i - 1]) for i in range(1, n)]
    return sum(trs) / len(trs) if trs else 5.0

def estimate_adx(prices: list[float], period: int = 14) -> float:
    if len(prices) < period:
        return 20.0
    recent = prices[-period:]
    rng = max(recent) - min(recent)
    avg = sum(recent) / len(recent)
    return min(60.0, max(10.0, (rng / avg) * 1000))

def is_session(hour_utc: int) -> tuple[bool, str]:
    """Returns (is_tradable_session, session_name)"""
    in_ny = 12 <= hour_utc < 21
    in_ld = 7  <= hour_utc < 16
    in_as = hour_utc >= 22 or hour_utc < 8 # Asian session included
    
    if in_ny and in_ld:
        return True, "LONDON/NY OVERLAP (KILLZONE)"
    if in_ny:
        return True, "NEW YORK"
    if in_ld:
        return True, "LONDON"
    if in_as:
        return True, "ASIAN"
    return False, "OFF SESSION"

# ─────────────────────────────────────────────
# MAIN ANALYSIS ENGINE
# ─────────────────────────────────────────────
def analyze(ticks: deque[Tick], last_signal_dir: int) -> Optional[AnalysisResult]:
    if len(ticks) < 5:
        return None

    tick_list = list(ticks)
    prices = [t.price for t in tick_list]
    latest = tick_list[-1]
    price = latest.price

    n = len(prices)
    ema9   = calc_ema(prices, 9)
    ema21  = calc_ema(prices, 21)
    ema50  = calc_ema(prices, min(50,  n))
    ema200 = calc_ema(prices, min(200, n))
    vwap   = calc_vwap(tick_list[-50:])
    rsi    = calc_rsi(prices, 14)
    # Simulating 5m RSI by using a shorter window if available, otherwise just rsi
    rsi5m  = calc_rsi(prices, min(5, n-1)) if n > 5 else rsi
    macd_l, macd_s, _ = calc_macd(prices)
    adx    = estimate_adx(prices, 14)
    atr    = calc_atr(prices, 14)

    hi14 = max(prices[-min(14, n):])
    lo14 = min(prices[-min(14, n):])

    # Prev EMA for crossover detection
    prev_ema9  = calc_ema(prices[:-1], min(9,  n-1)) if n > 1 else ema9
    prev_ema21 = calc_ema(prices[:-1], min(21, n-1)) if n > 1 else ema21
    ema_cross_up   = ema9 > ema21 and prev_ema9 <= prev_ema21
    ema_cross_down = ema9 < ema21 and prev_ema9 >= prev_ema21

    # Volatility proxy for Volume (since Gold API has no volume)
    vol_high = abs(price - vwap) > atr * 0.3
    vol_status = "HIGH" if vol_high else "LOW"

    # ── V.02 DUAL SCORE LOGIC ──────────────────
    # bull_score (out of 7)
    bull_score = sum([
        price > vwap,
        rsi > 50,
        macd_l > macd_s,
        ema9 > ema21,
        adx > 25 and price > ema9,
        vol_high and price > prices[-2] if n > 1 else False, # volume > volAvg and close > open
        rsi5m > 50
    ])
    
    # bear_score (out of 7)
    bear_score = sum([
        price < vwap,
        rsi < 50,
        macd_l < macd_s,
        ema9 < ema21,
        adx > 25 and price < ema9,
        vol_high and price < prices[-2] if n > 1 else False, # volume > volAvg and close < open
        rsi5m < 50
    ])

    bull_pct = round((bull_score / 7) * 100)
    bear_pct = round((bear_score / 7) * 100)

    # V.02 Bias Logic
    diff = bull_pct - bear_pct
    if diff >= 40:    bias = "STRONG BULL"
    elif diff <= -40: bias = "STRONG BEAR"
    elif diff > 0:    bias = "MILD BULL"
    elif diff < 0:    bias = "MILD BEAR"
    else:             bias = "NEUTRAL"

    # ── REGIME (V.03 Advanced) ──────────────────
    is_bull_trend  = ema9 > ema21 and ema21 > ema50 and price > ema50
    is_bear_trend  = ema9 < ema21 and ema21 < ema50 and price < ema50
    is_range       = adx < 22 and abs(price - vwap) < atr
    is_bull_break  = price > hi14 * 1.0001 and vol_high
    is_bear_break  = price < lo14 * 0.9999 and vol_high
    is_expanding   = atr > calc_atr(prices, min(28, n)) * 1.2 if n >= 14 else False

    if is_bull_break:  regime = "BULL BREAKOUT"
    elif is_bear_break:regime = "BEAR BREAKOUT"
    elif is_bull_trend:regime = "BULL TREND"
    elif is_bear_trend:regime = "BEAR TREND"
    elif is_range:     regime = "RANGE"
    elif is_expanding: regime = "EXPANSION"
    else:              regime = "NEUTRAL"

    # ── SMC / ICT (V.03 Advanced) ───────────────
    def is_pivot_high(p, i):
        if i < 2 or i >= len(p) - 1: return False
        return p[i] > p[i-1] and p[i] > p[i-2] and p[i] >= p[i+1]
    def is_pivot_low(p, i):
        if i < 2 or i >= len(p) - 1: return False
        return p[i] < p[i-1] and p[i] < p[i-2] and p[i] <= p[i+1]

    last_ph, last_pl = None, None
    for i in range(2, n-1):
        if is_pivot_high(prices, i): last_ph = prices[i]
        if is_pivot_low(prices, i):  last_pl = prices[i]

    hi20 = max(prices[-min(20, n):])
    lo20 = min(prices[-min(20, n):])
    liq_sweep_bull = price < lo20 * 1.0002 and prices[-1] > prices[-2] if n >= 2 else False
    liq_sweep_bear = price > hi20 * 0.9998 and prices[-1] < prices[-2] if n >= 2 else False
    bull_bos = price > hi20 and (prices[-2] <= hi20 if n >= 2 else False)
    bear_bos = price < lo20 and (prices[-2] >= lo20 if n >= 2 else False)
    bull_fvg = prices[-1] > prices[-3] * 1.001 if n >= 3 else False
    bear_fvg = prices[-1] < prices[-3] * 0.999 if n >= 3 else False
    choch_bull = is_bear_trend and last_ph and price > last_ph
    choch_bear = is_bull_trend and last_pl and price < last_pl

    # Fibonacci
    day_hi = max(prices)
    day_lo = min(prices)
    fib618 = day_hi - (day_hi - day_lo) * 0.618
    fib500 = day_hi - (day_hi - day_lo) * 0.500
    near_fib = abs(price - fib618) < atr * 0.4 or abs(price - fib500) < atr * 0.4

    # ── SESSION ──────────────────────────────────
    h = datetime.now(timezone.utc).hour
    in_tradable, session_name = is_session(h)

    # ── SIGNALS ──────────────────────────────────
    # Primary EMA cross (V.02) + Enhancement (V.03)
    # RELAXED: Minimum Confluence (Score >= 4) and Tradable Session
    buy_cond  = (ema_cross_up  or bull_bos or liq_sweep_bull) and bull_score >= MIN_CONFLUENCE and in_tradable
    sell_cond = (ema_cross_down or bear_bos or liq_sweep_bear) and bear_score >= MIN_CONFLUENCE and in_tradable

    signal      = "WAIT"
    signal_type = ""
    if buy_cond  and last_signal_dir <= 0:
        signal = "BUY"
        if ema_cross_up:   signal_type = "EMA_CROSS"
        elif bull_bos:     signal_type = "BOS"
        elif liq_sweep_bull: signal_type = "LIQ_SWEEP"
    elif sell_cond and last_signal_dir >= 0:
        signal = "SELL"
        if ema_cross_down: signal_type = "EMA_CROSS"
        elif bear_bos:     signal_type = "BOS"
        elif liq_sweep_bear: signal_type = "LIQ_SWEEP"

    # Scale signal (V.02/V.03 hybrid)
    scale_up   = last_signal_dir == 1 and bull_score >= 6 and in_kz and \
                 price <= ema9 * 1.002 and price >= ema21 * 0.998
    scale_down = last_signal_dir == -1 and bear_score >= 6 and in_kz and \
                 price >= ema9 * 0.998 and price <= ema21 * 1.002

    # ── TRADE SETUP ──────────────────────────────
    setup = None
    if signal != "WAIT":
        direction = 1 if signal == "BUY" else -1
        risk = atr * ATR_MULT
        sl   = price - risk if direction == 1 else price + risk
        tps  = [price + risk * r * direction for r in [1, 2, 3, 4, 5]]
        setup = TradeSetup(
            direction=direction, entry=price, sl=sl,
            tp1=tps[0], tp2=tps[1], tp3=tps[2],
            tp4=tps[3], tp5=tps[4], risk=risk,
            signal_type=signal_type
        )

    return AnalysisResult(
        price=price, bid=latest.bid, ask=latest.ask,
        ema9=ema9, ema21=ema21, ema50=ema50, ema200=ema200,
        vwap=vwap, rsi=rsi, rsi5m=rsi5m, macd_line=macd_l, macd_sig=macd_s,
        adx=adx, atr=atr, bull_score=bull_score, bear_score=bear_score,
        bull_pct=bull_pct, bear_pct=bear_pct, bias=bias, regime=regime,
        signal=signal, signal_type=signal_type,
        liq_sweep="BULL" if liq_sweep_bull else ("BEAR" if liq_sweep_bear else "—"),
        bos="BULL" if bull_bos else ("BEAR" if bear_bos else "—"),
        choch="BULL" if choch_bull else ("BEAR" if choch_bear else "—"),
        fvg="BULL FVG" if bull_fvg else ("BEAR FVG" if bear_fvg else "—"),
        near_fib=near_fib, scale_up=scale_up, scale_down=scale_down,
        in_session=in_tradable, session_name=session_name, vol_status=vol_status, setup=setup
    )

# ─────────────────────────────────────────────
# WHATSAPP ALERT
# ─────────────────────────────────────────────
async def send_whatsapp(session: aiohttp.ClientSession, message: str):
    wa_num, wa_key = get_config()
    if not wa_num or not wa_key:
        print(f"  [WA] Error: Missing WA_NUMBER or WA_API_KEY environment variables.")
        return
    
    # Ensure phone number has a '+' prefix if it doesn't already
    phone = wa_num.strip()
    if not phone.startswith('+'):
        phone = '+' + phone

    try:
        # CallMeBot often prefers parameters directly in the URL for better compatibility
        # and explicit encoding of the message
        encoded_msg = message.replace('\n', '%0A')
        url = f"{CALLMEBOT_URL}?phone={phone}&text={encoded_msg}&apikey={wa_key}"
        
        async with session.get(url, timeout=aiohttp.ClientTimeout(total=15)) as r:
            res_text = await r.text()
            if r.status in [200, 210]:
                print(f"  [WA] Success! API responded with {r.status}")
                if r.status == 210:
                    print("  [WA] Note: Message was queued by CallMeBot (Rate limit).")
            else:
                print(f"  [WA] FAILED! Status: {r.status}")
                print(f"  [WA] Response: {res_text[:200]}") # Print first 200 chars of error
    except Exception as e:
        print(f"  [WA] Connection Error: {e}")

def build_alert(r: AnalysisResult) -> str:
    s = r.setup
    # Simplified message format to avoid potential character encoding issues or length limits
    lines = [
        f"MAEX {r.signal} XAUUSD",
        f"Price: {r.price:.2f}",
        f"SL: {s.sl:.2f}",
        f"TP: {s.tp1:.2f} | {s.tp2:.2f} | {s.tp3:.2f}",
        f"Score: {r.bull_score}/7",
        f"Bias: {r.bias}"
    ]
    return "\n".join(lines)

# ─────────────────────────────────────────────
# DISPLAY
# ─────────────────────────────────────────────
RESET = "\033[0m"
BOLD  = "\033[1m"
GREEN = "\033[92m"
RED   = "\033[91m"
GOLD  = "\033[93m"
CYAN  = "\033[96m"
GRAY  = "\033[90m"
BLUE  = "\033[94m"

def color(text: str, clr: str) -> str:
    return f"{clr}{text}{RESET}"

def print_dashboard(r: AnalysisResult, tick_num: int, last_sig_info: str = ""):
    os.system("clear" if os.name != "nt" else "cls")
    now = datetime.now(timezone.utc).strftime("%H:%M:%S UTC")
    
    print(color("═" * 60, GOLD))
    print(color("  ⚡ XAUUSD SNIPER V.04 — MAEX  [PYTHON ENGINE]", GOLD))
    print(color(f"  {now}  ·  Tick #{tick_num}", GRAY))
    print(color("═" * 60, GOLD))
    print()

    # Price
    price_col = GREEN if r.price >= r.bid else RED
    print(color(f"  XAU/USD  {r.price:>10.2f}", price_col) +
          color(f"   Bid: {r.bid:.2f}  Ask: {r.ask:.2f}", GRAY))
    print()

    # Regime & Bias (V.02 Style Header)
    reg_col = GREEN if "BULL" in r.regime else (RED if "BEAR" in r.regime else GOLD)
    bia_col = GREEN if "BULL" in r.bias else (RED if "BEAR" in r.bias else GRAY)
    print(color(f"  MARKET BIAS : {r.bias:<25}", bia_col) + color(f"  REGIME: {r.regime}", reg_col))
    print(color(f"  SESSION     : {r.session_name}", CYAN if r.in_session else GRAY))
    print()

    # Scores (V.02 Style)
    bull_bar = "█" * int(r.bull_pct / 5) + "░" * (20 - int(r.bull_pct / 5))
    bear_bar = "█" * int(r.bear_pct / 5) + "░" * (20 - int(r.bear_pct / 5))
    print(color(f"  BULL SCORE {r.bull_score}/7  [{bull_bar}] {r.bull_pct}%", GREEN))
    print(color(f"  BEAR SCORE {r.bear_score}/7  [{bear_bar}] {r.bear_pct}%", RED))
    print()

    # Indicators (V.02 Aligned)
    def ind(name, val, is_bull):
        c = GREEN if is_bull else RED
        return f"  {name:<14} {color(str(val), c)}"
    
    print(ind("Price/VWAP",  "ABOVE" if r.price > r.vwap else "BELOW", r.price > r.vwap))
    print(ind("RSI (14)",    f"{r.rsi:.1f}", r.rsi > 50))
    print(ind("MACD Trend",  "BULL" if r.macd_line > r.macd_sig else "BEAR", r.macd_line > r.macd_sig))
    print(ind("ADX Power",   f"{r.adx:.1f}", r.adx > 25))
    print(ind("EMA Cross",   "BULL" if r.ema9 > r.ema21 else "BEAR", r.ema9 > r.ema21))
    print(ind("Vol Status",  r.vol_status, r.vol_status == "HIGH"))
    print(ind("5m RSI",      f"{r.rsi5m:.1f}", r.rsi5m > 50))
    print()

    # SMC / ICT (V.03/V.04 Extras)
    print(color("  ── SMC / ICT ANALYTICS ──", GOLD))
    print(color(f"  Liq Sweep : {r.liq_sweep}", GREEN if r.liq_sweep == "BULL" else (RED if r.liq_sweep == "BEAR" else GRAY)))
    print(color(f"  BOS       : {r.bos}",       GREEN if r.bos == "BULL" else (RED if r.bos == "BEAR" else GRAY)))
    print(color(f"  FVG       : {r.fvg}",       GREEN if "BULL" in r.fvg else (RED if "BEAR" in r.fvg else GRAY)))
    print(color(f"  Near Fib  : {'YES' if r.near_fib else 'NO'}", GOLD if r.near_fib else GRAY))
    print()

    # Signal
    if r.signal == "BUY":
        sc = GREEN
    elif r.signal == "SELL":
        sc = RED
    else:
        sc = GRAY
    print(color("═" * 60, GOLD))
    sig_line = f"  STATUS: {r.signal}  [{r.signal_type or 'WAIT'}]"
    print(color(sig_line, sc) + BOLD)

    if r.setup:
        s = r.setup
        print(color(f"  Entry : {s.entry:.2f}", CYAN))
        print(color(f"  SL    : {s.sl:.2f}",    RED))
        print(color(f"  TP1   : {s.tp1:.2f}  TP2: {s.tp2:.2f}  TP3: {s.tp3:.2f}", GREEN))
        print(color(f"  TP4   : {s.tp4:.2f}  TP5: {s.tp5:.2f}", GREEN))
        print(color(f"  Risk  : {s.risk:.2f} pts", GOLD))

    if last_sig_info:
        print(color(f"\n  LAST SIGNAL: {last_sig_info}", GOLD))

    if r.scale_up:
        print(color("  △ SCALE UP SIGNAL — ADD TO POSITION", CYAN))
    if r.scale_down:
        print(color("  ▽ SCALE DOWN SIGNAL — ADD TO POSITION", CYAN))

    print(color("═" * 60, GOLD))
    print(color("  Sniper Mode: MAEX V.04  ·  Refreshes 5s", GRAY))

# ─────────────────────────────────────────────
# MAIN LOOP
# ─────────────────────────────────────────────
async def main():
    print(color("\n  ⚡ Starting XAUUSD Sniper Python Engine V.04...", GOLD))
    print(color(f"  [CONFIG] Min Confluence: {MIN_CONFLUENCE}/7", GRAY))
    print(color(f"  [CONFIG] Rate Limit: {MAX_ALERTS_PER_PERIOD} per {PERIOD_MINUTES}m\n", GRAY))
    
    ticks: deque[Tick] = deque(maxlen=200)
    last_signal_dir = 0
    tick_num = 0
    last_sig_info = "None yet"
    
    # Alert Rate Limiter
    alert_history = deque() # Stores timestamps of sent alerts

    async with aiohttp.ClientSession() as http:
        while True:
            try:
                async with http.get(GOLD_API, timeout=aiohttp.ClientTimeout(total=8)) as resp:
                    if resp.status == 200:
                        data = await resp.json(content_type=None)
                        price = float(data.get("price", 0))
                        bid   = float(data.get("bid",   price - 0.15))
                        ask   = float(data.get("ask",   price + 0.15))
                        if price > 0:
                            ticks.append(Tick(price=price, bid=bid, ask=ask))
                            tick_num += 1

                            result = analyze(ticks, last_signal_dir)
                            if result:
                                print_dashboard(result, tick_num, last_sig_info)
                                
                                # High Probability Alert Logic
                                if result.signal != "WAIT":
                                    now_ts = time.time()
                                    now_str = datetime.now().strftime("%H:%M:%S")
                                    
                                    # Cleanup old alert timestamps (older than 240 mins)
                                    while alert_history and now_ts - alert_history[0] > PERIOD_MINUTES * 60:
                                        alert_history.popleft()
                                    
                                    # Check Rate Limit
                                    if len(alert_history) < MAX_ALERTS_PER_PERIOD:
                                        last_signal_dir = 1 if result.signal == "BUY" else -1
                                        alert_history.append(now_ts)
                                        
                                        last_sig_info = f"{result.signal} @ {result.price:.2f} ({now_str}) - SENT"
                                        alert = build_alert(result)
                                        # print_dashboard will clear this, so we update last_sig_info instead
                                        await send_whatsapp(http, alert)
                                    else:
                                        last_sig_info = f"{result.signal} @ {result.price:.2f} ({now_str}) - BLOCKED (Rate Limit)"
                    else:
                        print(color(f"  API error: HTTP {resp.status}", RED))
            except aiohttp.ClientError as e:
                print(color(f"  Network error: {e}", RED))
            except Exception as e:
                print(color(f"  Error: {e}", RED))

            await asyncio.sleep(REFRESH_SEC)

if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        print(color("\n  Sniper engine stopped.\n", GOLD))
