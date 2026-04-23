/**
 * XAUUSD Sniper System V.03 — Node.js Engine
 * KhanSaab © 2026
 *
 * Async live gold trading analysis with real price data.
 * Install: npm install axios
 * Run:     WA_NUMBER=+27712345678 WA_API_KEY=123456 node sniper_engine.js
 */

'use strict';
const axios = require('axios');

// ─────────────────────────────────────────────
const GOLD_API    = 'https://api.gold-api.com/price/XAU';
const CALLMEBOT   = 'https://api.callmebot.com/whatsapp.php';
const REFRESH_MS  = 5000;
const MAX_HISTORY = 200;
const ATR_MULT    = 1.5;
const MIN_CONF    = 5;

const WA_NUMBER   = process.env.WA_NUMBER  || '';
const WA_API_KEY  = process.env.WA_API_KEY || '';

// ─────────────────────────────────────────────
// COLORS
const C = {
  reset: '\x1b[0m', bold: '\x1b[1m',
  green: '\x1b[92m', red: '\x1b[91m',
  gold:  '\x1b[93m', cyan: '\x1b[96m', gray: '\x1b[90m',
};
const col = (text, c) => `${c}${text}${C.reset}`;

// ─────────────────────────────────────────────
// INDICATORS
function calcEMA(prices, period) {
  if (!prices.length) return 0;
  const p = Math.min(period, prices.length);
  const k = 2 / (p + 1);
  return prices.reduce((ema, price) => price * k + ema * (1 - k), prices[0]);
}

function calcRSI(prices, period = 14) {
  if (prices.length < period + 1) return 50;
  const deltas = [];
  for (let i = 1; i < prices.length; i++) deltas.push(prices[i] - prices[i - 1]);
  const gains = deltas.map(d => d > 0 ? d : 0);
  const losses = deltas.map(d => d < 0 ? -d : 0);

  let avgGain = gains.slice(0, period).reduce((a, b) => a + b, 0) / period;
  let avgLoss = losses.slice(0, period).reduce((a, b) => a + b, 0) / period;

  for (let i = period; i < gains.length; i++) {
    avgGain = (avgGain * (period - 1) + gains[i]) / period;
    avgLoss = (avgLoss * (period - 1) + losses[i]) / period;
  }
  if (avgLoss === 0) return 100;
  return 100 - (100 / (1 + avgGain / avgLoss));
}

function calcMACD(prices) {
  if (prices.length < 26) return { line: 0, sig: 0, hist: 0 };
  const macdLineHist = [];
  for (let i = 26; i <= prices.length; i++) {
    const slice = prices.slice(0, i);
    const fast = calcEMA(slice, 12);
    const slow = calcEMA(slice, 26);
    macdLineHist.push(fast - slow);
  }
  const line = macdLineHist[macdLineHist.length - 1];
  const sig = calcEMA(macdLineHist, 9);
  return { line, sig, hist: line - sig };
}

function calcVWAP(ticks) {
  if (!ticks.length) return 0;
  const recent = ticks.slice(-50);
  let sumPV = 0, sumW = 0;
  recent.forEach((t, i) => { sumPV += t.price * (i + 1); sumW += (i + 1); });
  return sumPV / sumW;
}

function calcATR(prices, period = 14) {
  const n = prices.length;
  if (n < 2) return 5;
  const p = Math.min(period, n - 1);
  let sum = 0;
  for (let i = 1; i <= p; i++) sum += Math.abs(prices[n - i] - prices[n - i - 1]);
  return sum / p;
}

function estimateADX(prices, period = 14) {
  if (prices.length < period) return 20;
  const sl = prices.slice(-period);
  const hi = Math.max(...sl), lo = Math.min(...sl);
  const avg = sl.reduce((a, b) => a + b, 0) / period;
  return Math.min(60, Math.max(10, (hi - lo) / avg * 1000));
}

function getSession() {
  const h = new Date().getUTCHours();
  const inNY = h >= 12 && h < 21;
  const inLD = h >= 7  && h < 16;
  const inAS = h >= 23 || h < 8;
  if (inNY && inLD) return [true,  'LONDON/NY KILLZONE'];
  if (inNY)         return [true,  'NEW YORK'];
  if (inLD)         return [true,  'LONDON'];
  if (inAS)         return [false, 'ASIAN'];
  return [false, 'OFF SESSION'];
}

// ─────────────────────────────────────────────
// ANALYSIS ENGINE
function analyze(ticks, lastSignalDir) {
  if (ticks.length < 5) return null;

  const prices = ticks.map(t => t.price);
  const n = prices.length;
  const latest = ticks[ticks.length - 1];
  const price = latest.price;

  const ema9   = calcEMA(prices, 9);
  const ema21  = calcEMA(prices, 21);
  const ema50  = calcEMA(prices, Math.min(50,  n));
  const ema200 = calcEMA(prices, Math.min(200, n));
  const vwap   = calcVWAP(ticks);
  const rsi    = calcRSI(prices, 14);
  const macd   = calcMACD(prices);
  const adx    = estimateADX(prices, 14);
  const atr    = calcATR(prices, 14);
  const [inKZ, sessName] = getSession();

  const p14 = Math.min(14, n);
  const hi14 = Math.max(...prices.slice(-p14));
  const lo14 = Math.min(...prices.slice(-p14));

  const prev = prices.slice(0, -1);
  const prevEMA9  = calcEMA(prev, Math.min(9,  prev.length));
  const prevEMA21 = calcEMA(prev, Math.min(21, prev.length));
  const emaCrossUp   = ema9 > ema21 && prevEMA9 <= prevEMA21;
  const emaCrossDown = ema9 < ema21 && prevEMA9 >= prevEMA21;
  const volHigh = Math.abs(price - vwap) > atr * 0.3;

  let bullConf = [
    price > vwap, rsi > 50, macd.line > macd.sig,
    ema9 > ema21, price > ema50, price > ema200,
    adx > 20 && ema9 > ema21, volHigh,
    ema9 > ema21 && ema21 > ema50, inKZ,
  ].filter(Boolean).length;
  const bearConf = 10 - bullConf;
  const bullPct  = Math.round((bullConf / 10) * 100);
  const bearPct  = 100 - bullPct;

  const diff = bullPct - bearPct;
  const bias = diff >= 40 ? 'STRONG BULL' : diff <= -40 ? 'STRONG BEAR' :
               diff > 0 ? 'MILD BULL' : diff < 0 ? 'MILD BEAR' : 'NEUTRAL';

  // Regime
  const isBullTrend = ema9 > ema21 && ema21 > ema50 && price > ema50;
  const isBearTrend = ema9 < ema21 && ema21 < ema50 && price < ema50;
  const isRange     = adx < 22 && Math.abs(price - vwap) < atr;
  const isBullBreak = price > hi14 * 1.0001 && volHigh;
  const isBearBreak = price < lo14 * 0.9999 && volHigh;
  const regime =
    isBullBreak ? 'BULL BREAKOUT' : isBearBreak ? 'BEAR BREAKOUT' :
    isBullTrend ? 'BULL TREND'    : isBearTrend ? 'BEAR TREND' :
    isRange     ? 'RANGE'         : 'NEUTRAL';

  // SMC
  const isPivotHigh = (p, i) => i >= 2 && i < p.length - 1 && p[i] > p[i-1] && p[i] > p[i-2] && p[i] >= p[i+1];
  const isPivotLow  = (p, i) => i >= 2 && i < p.length - 1 && p[i] < p[i-1] && p[i] < p[i-2] && p[i] <= p[i+1];
  let lastPH = null, lastPL = null;
  for (let i = 2; i < n - 1; i++) {
    if (isPivotHigh(prices, i)) lastPH = prices[i];
    if (isPivotLow(prices, i))  lastPL = prices[i];
  }

  const p20 = Math.min(20, n);
  const hi20 = Math.max(...prices.slice(-p20));
  const lo20 = Math.min(...prices.slice(-p20));
  const liqBull = n >= 2 && price < lo20 * 1.0002 && prices[n-1] > prices[n-2];
  const liqBear = n >= 2 && price > hi20 * 0.9998 && prices[n-1] < prices[n-2];
  const bullBOS = price > hi20 && (n >= 2 && prices[n-2] <= hi20);
  const bearBOS = price < lo20 && (n >= 2 && prices[n-2] >= lo20);
  const bullFVG = n >= 3 && prices[n-1] > prices[n-3] * 1.001;
  const bearFVG = n >= 3 && prices[n-1] < prices[n-3] * 0.999;

  const dayHi = Math.max(...prices), dayLo = Math.min(...prices);
  const fib618 = dayHi - (dayHi - dayLo) * 0.618;
  const fib500 = dayHi - (dayHi - dayLo) * 0.500;
  const nearFib = Math.abs(price - fib618) < atr * 0.4 || Math.abs(price - fib500) < atr * 0.4;

  // Signal
  const buyCond  = (emaCrossUp  || bullBOS || liqBull) && bullConf >= MIN_CONF && inKZ;
  const sellCond = (emaCrossDown || bearBOS || liqBear) && bearConf >= MIN_CONF && inKZ;

  let signal = 'WAIT', signalType = '';
  if (buyCond  && lastSignalDir <= 0) {
    signal = 'BUY';
    signalType = emaCrossUp ? 'EMA_CROSS' : bullBOS ? 'BOS' : 'LIQ_SWEEP';
  } else if (sellCond && lastSignalDir >= 0) {
    signal = 'SELL';
    signalType = emaCrossDown ? 'EMA_CROSS' : bearBOS ? 'BOS' : 'LIQ_SWEEP';
  }

  const scaleUp   = lastSignalDir === 1  && bullConf >= 7 && inKZ && price <= ema9 * 1.002 && price >= ema21 * 0.998;
  const scaleDown = lastSignalDir === -1 && bearConf >= 7 && inKZ && price >= ema9 * 0.998 && price <= ema21 * 1.002;

  let setup = null;
  if (signal !== 'WAIT') {
    const dir  = signal === 'BUY' ? 1 : -1;
    const risk = atr * ATR_MULT;
    setup = {
      direction: dir, entry: price,
      sl: price - risk * dir,
      tp1: price + risk * 1 * dir,
      tp2: price + risk * 2 * dir,
      tp3: price + risk * 3 * dir,
      tp4: price + risk * 4 * dir,
      tp5: price + risk * 5 * dir,
      risk, signalType,
    };
  }

  return {
    price, bid: latest.bid, ask: latest.ask,
    ema9, ema21, ema50, ema200, vwap, rsi, macd, adx, atr,
    bullConf, bearConf, bullPct, bearPct, bias, regime,
    signal, signalType,
    liqSweep: liqBull ? 'BULL' : liqBear ? 'BEAR' : '—',
    bos:  bullBOS ? 'BULL' : bearBOS ? 'BEAR' : '—',
    choch: (isBearTrend && lastPH && price > lastPH) ? 'BULL' : (isBullTrend && lastPL && price < lastPL) ? 'BEAR' : '—',
    fvg:  bullFVG ? 'BULL FVG' : bearFVG ? 'BEAR FVG' : '—',
    nearFib, scaleUp, scaleDown, inSession: inKZ, sessionName: sessName, setup,
  };
}

// ─────────────────────────────────────────────
// WHATSAPP
async function sendWA(msg) {
  if (!WA_NUMBER || !WA_API_KEY) return;
  const url = `${CALLMEBOT}?phone=${WA_NUMBER}&text=${encodeURIComponent(msg)}&apikey=${WA_API_KEY}`;
  try { await axios.get(url); console.log(col('  [WA] Alert sent', C.cyan)); }
  catch (e) { console.log(col(`  [WA] Error: ${e.message}`, C.red)); }
}

function buildAlert(r) {
  const s = r.setup;
  return [
    `⚡ XAUUSD SNIPER ${r.signal} [${r.signalType}]`,
    `Entry: ${r.price.toFixed(2)}`,
    `SL: ${s.sl.toFixed(2)}`,
    `TP1: ${s.tp1.toFixed(2)} | TP2: ${s.tp2.toFixed(2)} | TP3: ${s.tp3.toFixed(2)}`,
    `Conf: ${r.bullConf}/10 (${r.bullPct}% BULL)`,
    `Bias: ${r.bias}`, `Regime: ${r.regime}`, `Session: ${r.sessionName}`,
    'KhanSaab Sniper V.03 — Node.js Engine',
  ].join('\n');
}

// ─────────────────────────────────────────────
// DASHBOARD
function printDashboard(r, tick) {
  process.stdout.write('\x1b[2J\x1b[H');
  const sep = col('  ' + '═'.repeat(56), C.gold) + '\n';
  process.stdout.write(sep);
  console.log(col('  ⚡ XAUUSD SNIPER V.03 — KHANSAAB  [NODE.JS ENGINE]', C.gold));
  console.log(col(`  Tick #${tick}`, C.gray), '\n');

  const pc = r.price >= r.bid ? C.green : C.red;
  console.log(col(`  XAU/USD  ${r.price.toFixed(2).padStart(10)}`, pc) +
              col(`   Bid: ${r.bid.toFixed(2)}  Ask: ${r.ask.toFixed(2)}`, C.gray), '\n');

  const rc = r.regime.includes('BULL') ? C.green : r.regime.includes('BEAR') ? C.red : C.gold;
  console.log(col(`  Regime: ${r.regime}`, rc));
  console.log(col(`  Session: ${r.sessionName}`, r.inSession ? C.cyan : C.gray), '\n');

  const bull_bar = '#'.repeat(Math.round(r.bullPct/5)) + '.'.repeat(20 - Math.round(r.bullPct/5));
  const bear_bar = '#'.repeat(Math.round(r.bearPct/5)) + '.'.repeat(20 - Math.round(r.bearPct/5));
  console.log(col(`  BULL ${String(r.bullPct).padStart(3)}%  [${bull_bar}]`, C.green));
  console.log(col(`  BEAR ${String(r.bearPct).padStart(3)}%  [${bear_bar}]`, C.red), '\n');

  const ind = (n, v, b) => console.log(col(`  ${n.padEnd(14)} ${v}`, b ? C.green : C.red));
  ind('EMA 9/21',  r.ema9 > r.ema21 ? 'BULL' : 'BEAR', r.ema9 > r.ema21);
  ind('RSI 14',    r.rsi.toFixed(1), r.rsi > 50);
  ind('MACD',      r.macd.line > r.macd.sig ? 'BULL' : 'BEAR', r.macd.line > r.macd.sig);
  ind('VWAP',      r.price > r.vwap ? 'ABOVE' : 'BELOW', r.price > r.vwap);
  console.log(col(`  ${'ADX'.padEnd(14)} ${r.adx.toFixed(1)}`, r.adx > 25 ? C.green : C.gray), '\n');

  console.log(col('  ── SMC / ICT ──', C.gold));
  const smcC = v => v.includes('BULL') ? C.green : v.includes('BEAR') ? C.red : C.gray;
  ['liqSweep', 'bos', 'choch', 'fvg'].forEach(k => {
    const labels = { liqSweep: 'Liq Sweep', bos: 'BOS', choch: 'CHoCH', fvg: 'FVG' };
    console.log(col(`  ${labels[k].padEnd(12)}: ${r[k]}`, smcC(r[k])));
  });
  console.log(col(`  ${'Near Fib'.padEnd(12)}: ${r.nearFib ? 'YES' : 'NO'}`, r.nearFib ? C.gold : C.gray), '\n');

  process.stdout.write(sep);
  const sc = r.signal === 'BUY' ? C.green : r.signal === 'SELL' ? C.red : C.gray;
  console.log(col(`  SIGNAL: ${r.signal}  [${r.signalType || '—'}]`, sc));
  if (r.setup) {
    const s = r.setup;
    console.log(col(`  Entry : ${s.entry.toFixed(2)}`, C.cyan));
    console.log(col(`  SL    : ${s.sl.toFixed(2)}`,    C.red));
    console.log(col(`  TP1: ${s.tp1.toFixed(2)}  TP2: ${s.tp2.toFixed(2)}  TP3: ${s.tp3.toFixed(2)}`, C.green));
    console.log(col(`  TP4: ${s.tp4.toFixed(2)}  TP5: ${s.tp5.toFixed(2)}`, C.green));
    console.log(col(`  Risk  : ${s.risk.toFixed(2)} pts`, C.gold));
  }
  if (r.scaleUp)   console.log(col('  △ SCALE UP — ADD TO POSITION', C.cyan));
  if (r.scaleDown) console.log(col('  ▽ SCALE DOWN — ADD TO POSITION', C.cyan));
  process.stdout.write(sep);
  console.log(col('  Refreshes every 5s  ·  Ctrl+C to stop', C.gray));
}

// ─────────────────────────────────────────────
// MAIN LOOP
async function main() {
  console.log(col('\n  ⚡ Starting XAUUSD Sniper Node.js Engine...\n', C.gold));
  const ticks = [];
  let lastSignalDir = 0, tickNum = 0;

  while (true) {
    try {
      const { data } = await axios.get(GOLD_API, { timeout: 8000 });
      const price = parseFloat(data.price);
      if (price > 0) {
        const bid = parseFloat(data.bid) || price - 0.15;
        const ask = parseFloat(data.ask) || price + 0.15;
        ticks.push({ price, bid, ask, ts: Date.now() });
        if (ticks.length > MAX_HISTORY) ticks.shift();
        tickNum++;

        const result = analyze(ticks, lastSignalDir);
        if (result) {
          printDashboard(result, tickNum);
          if (result.signal !== 'WAIT') {
            lastSignalDir = result.signal === 'BUY' ? 1 : -1;
            await sendWA(buildAlert(result));
          }
        }
      }
    } catch (e) {
      console.error(col(`  Error: ${e.message}`, C.red));
    }
    await new Promise(r => setTimeout(r, REFRESH_MS));
  }
}

main();
