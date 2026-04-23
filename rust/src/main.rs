// XAUUSD Sniper System V.03 — Rust Engine
// KhanSaab © 2026
//
// Blazing-fast async live gold trading analysis.
// Real price via reqwest, all indicators computed, signals fired, WhatsApp alerts sent.
//
// Build:  cargo build --release
// Run:    WA_NUMBER=+27712345678 WA_API_KEY=123456 cargo run --release

use std::collections::VecDeque;
use std::env;
use std::time::{SystemTime, UNIX_EPOCH};
use reqwest::Client;
use serde::Deserialize;
use tokio::time::{sleep, Duration};

// ─────────────────────────────────────────────
// CONFIG
// ─────────────────────────────────────────────
const GOLD_API:     &str = "https://api.gold-api.com/price/XAU";
const CALLMEBOT:    &str = "https://api.callmebot.com/whatsapp.php";
const REFRESH_SECS: u64  = 5;
const MAX_HISTORY:  usize = 200;
const ATR_MULT:     f64   = 1.5;
const MIN_CONF:     i32   = 5;

// ─────────────────────────────────────────────
// TERMINAL COLORS
// ─────────────────────────────────────────────
const RESET: &str  = "\x1b[0m";
const BOLD:  &str  = "\x1b[1m";
const GREEN: &str  = "\x1b[92m";
const RED:   &str  = "\x1b[91m";
const GOLD:  &str  = "\x1b[93m";
const CYAN:  &str  = "\x1b[96m";
const GRAY:  &str  = "\x1b[90m";

// ─────────────────────────────────────────────
// DATA STRUCTURES
// ─────────────────────────────────────────────
#[derive(Deserialize, Debug)]
struct GoldApiResponse {
    price: Option<f64>,
    bid:   Option<f64>,
    ask:   Option<f64>,
    ch:    Option<f64>,
    chp:   Option<f64>,
}

#[derive(Clone, Debug)]
struct Tick {
    price: f64,
    bid:   f64,
    ask:   f64,
    ts:    u64,
}

#[derive(Debug, Clone)]
struct TradeSetup {
    direction:   i32,
    entry:       f64,
    sl:          f64,
    tp1:         f64,
    tp2:         f64,
    tp3:         f64,
    tp4:         f64,
    tp5:         f64,
    risk:        f64,
    signal_type: String,
}

#[derive(Debug)]
struct AnalysisResult {
    price:        f64,
    bid:          f64,
    ask:          f64,
    ema9:         f64,
    ema21:        f64,
    ema50:        f64,
    ema200:       f64,
    vwap:         f64,
    rsi:          f64,
    macd_line:    f64,
    macd_sig:     f64,
    adx:          f64,
    atr:          f64,
    bull_conf:    i32,
    bear_conf:    i32,
    bull_pct:     f64,
    bear_pct:     f64,
    bias:         String,
    regime:       String,
    signal:       String,
    signal_type:  String,
    liq_sweep:    String,
    bos:          String,
    choch:        String,
    fvg:          String,
    near_fib:     bool,
    scale_up:     bool,
    scale_down:   bool,
    in_session:   bool,
    session_name: String,
    setup:        Option<TradeSetup>,
}

// ─────────────────────────────────────────────
// INDICATORS
// ─────────────────────────────────────────────
fn calc_ema(prices: &[f64], period: usize) -> f64 {
    if prices.is_empty() { return 0.0; }
    let p = period.min(prices.len());
    let k = 2.0 / (p as f64 + 1.0);
    prices.iter().fold(prices[0], |ema, &price| price * k + ema * (1.0 - k))
}

fn calc_rsi(prices: &[f64], period: usize) -> f64 {
    let n = prices.len();
    if n < period + 1 { return 50.0; }
    
    let deltas: Vec<f64> = (1..n).map(|i| prices[i] - prices[i-1]).collect();
    let gains: Vec<f64> = deltas.iter().map(|&d| if d > 0.0 { d } else { 0.0 }).collect();
    let losses: Vec<f64> = deltas.iter().map(|&d| if d < 0.0 { -d } else { 0.0 }).collect();
    
    let mut avg_gain: f64 = gains[..period].iter().sum::<f64>() / period as f64;
    let mut avg_loss: f64 = losses[..period].iter().sum::<f64>() / period as f64;
    
    for i in period..gains.len() {
        avg_gain = (avg_gain * (period as f64 - 1.0) + gains[i]) / period as f64;
        avg_loss = (avg_loss * (period as f64 - 1.0) + losses[i]) / period as f64;
    }
    
    if avg_loss < 1e-9 { return 100.0; }
    100.0 - (100.0 / (1.0 + avg_gain / avg_loss))
}

fn calc_macd(prices: &[f64]) -> (f64, f64, f64) {
    if prices.len() < 26 { return (0.0, 0.0, 0.0); }
    
    let mut macd_line_hist = Vec::new();
    for i in 26..=prices.len() {
        let slice = &prices[..i];
        let fast = calc_ema(slice, 12);
        let slow = calc_ema(slice, 26);
        macd_line_hist.push(fast - slow);
    }
    
    let line = *macd_line_hist.last().unwrap();
    let sig = calc_ema(&macd_line_hist, 9);
    (line, sig, line - sig)
}

fn calc_vwap(ticks: &VecDeque<Tick>) -> f64 {
    if ticks.is_empty() { return 0.0; }
    let recent: Vec<&Tick> = ticks.iter().rev().take(50).collect();
    let (sum_pv, sum_w) = recent.iter().enumerate()
        .fold((0f64, 0f64), |(spv, sw), (i, t)| {
            let w = (i + 1) as f64;
            (spv + t.price * w, sw + w)
        });
    sum_pv / sum_w
}

fn calc_atr(prices: &[f64], period: usize) -> f64 {
    let n = prices.len();
    if n < 2 { return 5.0; }
    let p = period.min(n - 1);
    let sum: f64 = (1..=p).map(|i| (prices[n - i] - prices[n - i - 1]).abs()).sum();
    sum / p as f64
}

fn estimate_adx(prices: &[f64], period: usize) -> f64 {
    let n = prices.len();
    if n < period { return 20.0; }
    let slice = &prices[n - period..];
    let hi = slice.iter().cloned().fold(f64::NEG_INFINITY, f64::max);
    let lo = slice.iter().cloned().fold(f64::INFINITY, f64::min);
    let avg = slice.iter().sum::<f64>() / period as f64;
    if avg < 1e-9 { return 20.0; }
    ((hi - lo) / avg * 1000.0).min(60.0).max(10.0)
}

fn get_session() -> (bool, &'static str) {
    use std::time::{SystemTime, UNIX_EPOCH};
    let secs = SystemTime::now().duration_since(UNIX_EPOCH).unwrap().as_secs();
    let h = ((secs / 3600) % 24) as u64;
    let in_ny = h >= 12 && h < 21;
    let in_ld = h >= 7  && h < 16;
    let in_as = h >= 23 || h < 8;
    if in_ny && in_ld { (true,  "LONDON/NY KILLZONE") }
    else if in_ny     { (true,  "NEW YORK") }
    else if in_ld     { (true,  "LONDON") }
    else if in_as     { (false, "ASIAN") }
    else              { (false, "OFF SESSION") }
}

// ─────────────────────────────────────────────
// MAIN ANALYSIS ENGINE
// ─────────────────────────────────────────────
fn analyze(ticks: &VecDeque<Tick>, last_signal_dir: i32) -> Option<AnalysisResult> {
    if ticks.len() < 5 { return None; }

    let prices: Vec<f64> = ticks.iter().map(|t| t.price).collect();
    let n = prices.len();
    let latest = ticks.back().unwrap();
    let price = latest.price;

    let ema9   = calc_ema(&prices, 9);
    let ema21  = calc_ema(&prices, 21);
    let ema50  = calc_ema(&prices, 50.min(n));
    let ema200 = calc_ema(&prices, 200.min(n));
    let vwap   = calc_vwap(ticks);
    let rsi    = calc_rsi(&prices, 14);
    let (macd_line, macd_sig, _macd_hist) = calc_macd(&prices);
    let adx    = estimate_adx(&prices, 14);
    let atr    = calc_atr(&prices, 14);

    let p14 = 14.min(n);
    let hi14 = prices[n-p14..].iter().cloned().fold(f64::NEG_INFINITY, f64::max);
    let lo14 = prices[n-p14..].iter().cloned().fold(f64::INFINITY,    f64::min);

    // EMA cross
    let prev = if n > 1 { &prices[..n-1] } else { &prices[..] };
    let prev_ema9  = calc_ema(prev, 9.min(prev.len()));
    let prev_ema21 = calc_ema(prev, 21.min(prev.len()));
    let ema_cross_up   = ema9 > ema21 && prev_ema9 <= prev_ema21;
    let ema_cross_down = ema9 < ema21 && prev_ema9 >= prev_ema21;
    let vol_high = (price - vwap).abs() > atr * 0.3;

    // Session
    let (in_kz, session_name) = get_session();

    // Confluence
    let bull_conf = [
        price > vwap,
        rsi > 50.0,
        macd_line > macd_sig,
        ema9 > ema21,
        price > ema50,
        price > ema200,
        adx > 20.0 && ema9 > ema21,
        vol_high,
        ema9 > ema21 && ema21 > ema50,
        in_kz,
    ].iter().filter(|&&b| b).count() as i32;
    let bear_conf  = 10 - bull_conf;
    let bull_pct   = bull_conf as f64 / 10.0 * 100.0;
    let bear_pct   = 100.0 - bull_pct;

    let diff = bull_pct - bear_pct;
    let bias = if diff >= 40.0      { "STRONG BULL".to_string() }
               else if diff <= -40.0{ "STRONG BEAR".to_string() }
               else if diff > 0.0   { "MILD BULL".to_string() }
               else if diff < 0.0   { "MILD BEAR".to_string() }
               else                 { "NEUTRAL".to_string() };

    // Regime
    let is_bull_trend  = ema9 > ema21 && ema21 > ema50 && price > ema50;
    let is_bear_trend  = ema9 < ema21 && ema21 < ema50 && price < ema50;
    let is_range       = adx < 22.0 && (price - vwap).abs() < atr;
    let is_bull_break  = price > hi14 * 1.0001 && vol_high;
    let is_bear_break  = price < lo14 * 0.9999 && vol_high;
    let regime = if is_bull_break        { "BULL BREAKOUT" }
                 else if is_bear_break   { "BEAR BREAKOUT" }
                 else if is_bull_trend   { "BULL TREND" }
                 else if is_bear_trend   { "BEAR TREND" }
                 else if is_range        { "RANGE" }
                 else                   { "NEUTRAL" }
                 .to_string();

    // SMC
    let is_pivot_high = |p: &[f64], i: usize| -> bool {
        if i < 2 || i >= p.len() - 1 { return false; }
        p[i] > p[i-1] && p[i] > p[i-2] && p[i] >= p[i+1]
    };
    let is_pivot_low = |p: &[f64], i: usize| -> bool {
        if i < 2 || i >= p.len() - 1 { return false; }
        p[i] < p[i-1] && p[i] < p[i-2] && p[i] <= p[i+1]
    };
    let mut last_ph = None;
    let mut last_pl = None;
    for i in 2..n-1 {
        if is_pivot_high(&prices, i) { last_ph = Some(prices[i]); }
        if is_pivot_low(&prices, i)  { last_pl = Some(prices[i]); }
    }

    let p20 = 20.min(n);
    let hi20 = prices[n-p20..].iter().cloned().fold(f64::NEG_INFINITY, f64::max);
    let lo20 = prices[n-p20..].iter().cloned().fold(f64::INFINITY,    f64::min);
    let liq_bull = n >= 2 && price < lo20 * 1.0002 && prices[n-1] > prices[n-2];
    let liq_bear = n >= 2 && price > hi20 * 0.9998 && prices[n-1] < prices[n-2];
    let bull_bos = price > hi20 && (n >= 2 && prices[n-2] <= hi20);
    let bear_bos = price < lo20 && (n >= 2 && prices[n-2] >= lo20);
    let bull_fvg = n >= 3 && prices[n-1] > prices[n-3] * 1.001;
    let bear_fvg = n >= 3 && prices[n-1] < prices[n-3] * 0.999;

    let day_hi = prices.iter().cloned().fold(f64::NEG_INFINITY, f64::max);
    let day_lo = prices.iter().cloned().fold(f64::INFINITY,    f64::min);
    let fib618 = day_hi - (day_hi - day_lo) * 0.618;
    let fib500 = day_hi - (day_hi - day_lo) * 0.500;
    let near_fib = (price - fib618).abs() < atr * 0.4 || (price - fib500).abs() < atr * 0.4;

    // Signals
    let buy_cond  = (ema_cross_up  || bull_bos || liq_bull) && bull_conf >= MIN_CONF && in_kz;
    let sell_cond = (ema_cross_down || bear_bos || liq_bear) && bear_conf >= MIN_CONF && in_kz;

    let (signal, signal_type) = if buy_cond && last_signal_dir <= 0 {
        let st = if ema_cross_up { "EMA_CROSS" } else if bull_bos { "BOS" } else { "LIQ_SWEEP" };
        ("BUY".to_string(), st.to_string())
    } else if sell_cond && last_signal_dir >= 0 {
        let st = if ema_cross_down { "EMA_CROSS" } else if bear_bos { "BOS" } else { "LIQ_SWEEP" };
        ("SELL".to_string(), st.to_string())
    } else {
        ("WAIT".to_string(), String::new())
    };

    let scale_up   = last_signal_dir == 1  && bull_conf >= 7 && in_kz
                     && price <= ema9 * 1.002 && price >= ema21 * 0.998;
    let scale_down = last_signal_dir == -1 && bear_conf >= 7 && in_kz
                     && price >= ema9 * 0.998 && price <= ema21 * 1.002;

    // Trade setup
    let setup = if signal != "WAIT" {
        let dir  = if signal == "BUY" { 1i32 } else { -1 };
        let risk = atr * ATR_MULT;
        let sl   = price - risk * dir as f64;
        Some(TradeSetup {
            direction: dir, entry: price, sl,
            tp1: price + risk * 1.0 * dir as f64,
            tp2: price + risk * 2.0 * dir as f64,
            tp3: price + risk * 3.0 * dir as f64,
            tp4: price + risk * 4.0 * dir as f64,
            tp5: price + risk * 5.0 * dir as f64,
            risk, signal_type: signal_type.clone(),
        })
    } else { None };

    Some(AnalysisResult {
        price, bid: latest.bid, ask: latest.ask,
        ema9, ema21, ema50, ema200, vwap, rsi, macd_line, macd_sig, adx, atr,
        bull_conf, bear_conf, bull_pct, bear_pct, bias, regime, signal, signal_type,
        liq_sweep: if liq_bull { "BULL" } else if liq_bear { "BEAR" } else { "—" }.to_string(),
        bos:       if bull_bos { "BULL" } else if bear_bos { "BEAR" } else { "—" }.to_string(),
        choch:     if is_bear_trend && last_ph.is_some() && price > last_ph.unwrap() { "BULL" } else if is_bull_trend && last_pl.is_some() && price < last_pl.unwrap() { "BEAR" } else { "—" }.to_string(),
        fvg:       if bull_fvg { "BULL FVG" } else if bear_fvg { "BEAR FVG" } else { "—" }.to_string(),
        near_fib, scale_up, scale_down, in_session: in_kz,
        session_name: session_name.to_string(), setup,
    })
}

// ─────────────────────────────────────────────
// WHATSAPP
// ─────────────────────────────────────────────
async fn send_whatsapp(client: &Client, number: &str, key: &str, msg: &str) {
    if number.is_empty() || key.is_empty() { return; }
    let url = format!("{}?phone={}&text={}&apikey={}", CALLMEBOT, number,
        urlencoding::encode(msg), key);
    match client.get(&url).send().await {
        Ok(_)  => println!("{CYAN}  [WA] Alert sent{RESET}"),
        Err(e) => println!("{RED}  [WA] Failed: {e}{RESET}"),
    }
}

fn build_alert(r: &AnalysisResult) -> String {
    let mut s = format!("⚡ XAUUSD SNIPER {} [{}]\n", r.signal, r.signal_type);
    if let Some(ref setup) = r.setup {
        s += &format!("Entry: {:.2}\nSL: {:.2}\nTP1: {:.2} | TP2: {:.2} | TP3: {:.2}\nRisk: {:.2} pts\n",
            setup.entry, setup.sl, setup.tp1, setup.tp2, setup.tp3, setup.risk);
    }
    s += &format!("Conf: {}/10 ({:.0}% BULL)\nBias: {}\nRegime: {}\nSession: {}\nKhanSaab Sniper V.03 — Rust Engine",
        r.bull_conf, r.bull_pct, r.bias, r.regime, r.session_name);
    s
}

// ─────────────────────────────────────────────
// DASHBOARD DISPLAY
// ─────────────────────────────────────────────
fn print_dashboard(r: &AnalysisResult, tick: u64) {
    print!("\x1b[2J\x1b[H");
    let sep = format!("{GOLD}  {'═'.to_string().repeat(58)}{RESET}\n", '═' = '═');
    // simplified sep:
    let sep = format!("{GOLD}  ══════════════════════════════════════════════════════{RESET}\n");

    print!("{sep}");
    println!("{GOLD}{BOLD}  ⚡ XAUUSD SNIPER V.03 — KHANSAAB  [RUST ENGINE]{RESET}");
    println!("{GRAY}  Tick #{tick}{RESET}\n");

    let pc = if r.price >= r.bid { GREEN } else { RED };
    println!("{pc}  XAU/USD  {:>10.2}{RESET}{GRAY}   Bid: {:.2}  Ask: {:.2}{RESET}\n",
        r.price, r.bid, r.ask);

    let rc = if r.regime.contains("BULL") { GREEN } else if r.regime.contains("BEAR") { RED } else { GOLD };
    let bc = if r.bias.contains("BULL") { GREEN } else { RED };
    println!("{rc}  Regime : {:<26}{RESET}{bc}  Bias: {}{RESET}", r.regime, r.bias);
    println!("{}{RESET}", if r.in_session { format!("{CYAN}  Session: {}", r.session_name) } else { format!("{GRAY}  Session: {}", r.session_name) });
    println!();

    let bull_bars = (r.bull_pct / 5.0) as usize;
    let bear_bars = (r.bear_pct / 5.0) as usize;
    println!("{GREEN}  BULL {:>3.0}%  [{}{}]{RESET}", r.bull_pct, "#".repeat(bull_bars), ".".repeat(20_usize.saturating_sub(bull_bars)));
    println!("{RED}  BEAR {:>3.0}%  [{}{}]{RESET}\n", r.bear_pct, "#".repeat(bear_bars), ".".repeat(20_usize.saturating_sub(bear_bars)));

    macro_rules! ind {
        ($name:expr, $val:expr, $bull:expr) => {
            let c = if $bull { GREEN } else { RED };
            println!("{c}  {:<14} {}{RESET}", $name, $val);
        }
    }
    ind!("EMA 9/21",  if r.ema9 > r.ema21 { "BULL" } else { "BEAR" }, r.ema9 > r.ema21);
    ind!("RSI 14",    format!("{:.1}", r.rsi),                         r.rsi > 50.0);
    ind!("MACD",      if r.macd_line > r.macd_sig { "BULL" } else { "BEAR" }, r.macd_line > r.macd_sig);
    ind!("VWAP",      if r.price > r.vwap { "ABOVE" } else { "BELOW" }, r.price > r.vwap);
    let ac = if r.adx > 25.0 { GREEN } else { GRAY };
    println!("{ac}  {:<14} {:.1}{RESET}", "ADX", r.adx);
    println!();

    println!("{GOLD}  ── SMC / ICT ──{RESET}");
    let smc_c = |v: &str| if v.contains("BULL") { GREEN } else if v.contains("BEAR") { RED } else { GRAY };
    println!("{}  Liq Sweep : {}{RESET}", smc_c(&r.liq_sweep), r.liq_sweep);
    println!("{}  BOS       : {}{RESET}", smc_c(&r.bos),       r.bos);
    println!("{}  CHoCH     : {}{RESET}", smc_c(&r.choch),     r.choch);
    println!("{}  FVG       : {}{RESET}", smc_c(&r.fvg),       r.fvg);
    println!("{}  Near Fib  : {}{RESET}", if r.near_fib { GOLD } else { GRAY }, if r.near_fib { "YES" } else { "NO" });
    println!();

    print!("{sep}");
    let sc = if r.signal == "BUY" { GREEN } else if r.signal == "SELL" { RED } else { GRAY };
    println!("{sc}{BOLD}  SIGNAL: {}  [{}]{RESET}", r.signal, r.signal_type);

    if let Some(ref s) = r.setup {
        println!("{CYAN}  Entry : {:.2}{RESET}", s.entry);
        println!("{RED}  SL    : {:.2}{RESET}", s.sl);
        println!("{GREEN}  TP1: {:.2}  TP2: {:.2}  TP3: {:.2}{RESET}", s.tp1, s.tp2, s.tp3);
        println!("{GREEN}  TP4: {:.2}  TP5: {:.2}{RESET}", s.tp4, s.tp5);
        println!("{GOLD}  Risk  : {:.2} pts{RESET}", s.risk);
    }
    if r.scale_up   { println!("{CYAN}  △ SCALE UP — ADD TO POSITION{RESET}"); }
    if r.scale_down { println!("{CYAN}  ▽ SCALE DOWN — ADD TO POSITION{RESET}"); }
    print!("{sep}");
    println!("{GRAY}  Refreshes every 5s  ·  Ctrl+C to stop{RESET}");
}

// ─────────────────────────────────────────────
// MAIN
// ─────────────────────────────────────────────
#[tokio::main]
async fn main() {
    println!("{GOLD}\n  ⚡ Starting XAUUSD Sniper Rust Engine...\n{RESET}");

    let wa_number = env::var("WA_NUMBER").unwrap_or_default();
    let wa_key    = env::var("WA_API_KEY").unwrap_or_default();

    let client = Client::builder()
        .timeout(Duration::from_secs(8))
        .user_agent("XAUSDSniper/3.0-Rust")
        .build()
        .expect("Failed to build HTTP client");

    let mut ticks: VecDeque<Tick> = VecDeque::with_capacity(MAX_HISTORY + 1);
    let mut last_signal_dir: i32 = 0;
    let mut tick_num: u64 = 0;

    loop {
        match client.get(GOLD_API).send().await {
            Ok(resp) => {
                if let Ok(data) = resp.json::<GoldApiResponse>().await {
                    if let Some(price) = data.price {
                        if price > 0.0 {
                            let bid = data.bid.unwrap_or(price - 0.15);
                            let ask = data.ask.unwrap_or(price + 0.15);
                            let ts  = SystemTime::now().duration_since(UNIX_EPOCH)
                                          .unwrap().as_secs();
                            ticks.push_back(Tick { price, bid, ask, ts });
                            if ticks.len() > MAX_HISTORY { ticks.pop_front(); }
                            tick_num += 1;

                            if let Some(result) = analyze(&ticks, last_signal_dir) {
                                print_dashboard(&result, tick_num);
                                if result.signal != "WAIT" {
                                    last_signal_dir = if result.signal == "BUY" { 1 } else { -1 };
                                    let alert = build_alert(&result);
                                    send_whatsapp(&client, &wa_number, &wa_key, &alert).await;
                                }
                            }
                        }
                    }
                }
            }
            Err(e) => eprintln!("{RED}  Fetch error: {e}{RESET}"),
        }

        sleep(Duration::from_secs(REFRESH_SECS)).await;
    }
}
