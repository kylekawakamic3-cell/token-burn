// ==UserScript==
// @name         Claude Usage -> ESP32 Lumberjack
// @namespace    https://github.com/kyle/token-tracker
// @version      1.0
// @description  Auto-detects your claude.ai usage (percent used + reset time) and forwards it to a local bridge that drives an ESP32 desk display.
// @match        https://claude.ai/*
// @run-at       document-start
// @grant        GM_xmlhttpRequest
// @connect      localhost
// @connect      127.0.0.1
// ==/UserScript==

(function () {
  'use strict';

  // ---- Config -------------------------------------------------------------
  const BRIDGE_URL = 'http://127.0.0.1:8765/usage'; // where the Python bridge listens
  const POST_MIN_INTERVAL_MS = 5000;   // don't spam the bridge more than once per 5s
  const DEBUG = true;                  // set false to quiet the console

  // ---- State --------------------------------------------------------------
  let lastSent = 0;
  let lastPayloadStr = '';

  function log(...args) { if (DEBUG) console.log('[usage-tracker]', ...args); }

  // ---- Heuristic extractor ------------------------------------------------
  // Claude's internal usage endpoint is undocumented and its exact field names
  // can change. Rather than hard-code one shape, we walk any JSON response and
  // look for: (a) something that reads as "fraction/percent used", and
  // (b) something that reads as a future reset timestamp.
  // If auto-detect ever misses, open the console, find the logged raw object,
  // and add its key names to the lists below.

  const PERCENT_KEYS = [
    'utilization', 'percent_used', 'percentUsed', 'usage_percent',
    'fraction_used', 'used_fraction', 'percentage', 'percent'
  ];
  const USED_KEYS  = ['used', 'used_tokens', 'usage', 'current', 'consumed'];
  const LIMIT_KEYS = ['limit', 'max', 'total', 'cap', 'allowance', 'quota'];
  const RESET_KEYS = [
    'resets_at', 'reset_at', 'resetsAt', 'resetAt', 'reset',
    'reset_time', 'next_reset', 'window_reset', 'expires_at', 'ends_at'
  ];

  function asNumber(v) {
    if (typeof v === 'number' && isFinite(v)) return v;
    if (typeof v === 'string' && v.trim() !== '' && !isNaN(Number(v))) return Number(v);
    return null;
  }

  // Try to read an epoch-seconds reset time from a value (number or ISO string).
  function asResetEpoch(v) {
    const n = asNumber(v);
    if (n !== null) {
      // Heuristic: treat large numbers as ms, smaller as seconds.
      const secs = n > 1e12 ? Math.round(n / 1000) : Math.round(n);
      const now = Math.floor(Date.now() / 1000);
      if (secs > now - 60 && secs < now + 60 * 60 * 24 * 14) return secs; // within +/- 2 weeks
    }
    if (typeof v === 'string') {
      const t = Date.parse(v);
      if (!isNaN(t)) return Math.round(t / 1000);
    }
    return null;
  }

  // Walk an object tree looking for a usage-like cluster.
  function extractUsage(root) {
    let best = null;

    function visit(node) {
      if (!node || typeof node !== 'object') return;

      let percent = null;
      let resetEpoch = null;
      let used = null, limit = null;

      for (const [k, v] of Object.entries(node)) {
        const key = k.toLowerCase();

        if (percent === null && PERCENT_KEYS.includes(key)) {
          const n = asNumber(v);
          if (n !== null) percent = n <= 1.0001 ? n * 100 : n; // accept fraction or percent
        }
        if (resetEpoch === null && RESET_KEYS.some(rk => key.includes(rk))) {
          const r = asResetEpoch(v);
          if (r !== null) resetEpoch = r;
        }
        if (used === null && USED_KEYS.includes(key)) used = asNumber(v);
        if (limit === null && LIMIT_KEYS.includes(key)) limit = asNumber(v);
      }

      // Derive percent from used/limit if not given directly.
      if (percent === null && used !== null && limit && limit > 0) {
        percent = (used / limit) * 100;
      }

      if (percent !== null && percent >= 0 && percent <= 100) {
        const candidate = { percent, resetEpoch };
        // Prefer candidates that also have a reset time.
        if (!best || (candidate.resetEpoch && !best.resetEpoch)) best = candidate;
      }

      for (const v of Object.values(node)) {
        if (v && typeof v === 'object') visit(v);
      }
    }

    try { visit(root); } catch (e) { /* ignore */ }
    return best;
  }

  function maybeHandleJson(url, text) {
    if (!text || text.length > 200000) return;
    let data;
    try { data = JSON.parse(text); } catch { return; }

    const found = extractUsage(data);
    if (!found) return;

    // Surface the raw object once so the user can tune key lists if needed.
    log('Detected usage from', url, '=>', found, '\nraw:', data);
    sendToBridge(found.percent, found.resetEpoch);
  }

  function sendToBridge(percent, resetEpoch) {
    const now = Date.now();
    const payload = {
      percent: Math.max(0, Math.min(100, Math.round(percent * 10) / 10)),
      reset_epoch: resetEpoch || 0,
      seconds_to_reset: resetEpoch ? Math.max(0, resetEpoch - Math.floor(now / 1000)) : 0,
      ts: Math.floor(now / 1000)
    };
    const payloadStr = JSON.stringify(payload);

    // De-dupe + rate-limit.
    if (payloadStr === lastPayloadStr && now - lastSent < 60000) return;
    if (now - lastSent < POST_MIN_INTERVAL_MS) return;
    lastSent = now;
    lastPayloadStr = payloadStr;

    GM_xmlhttpRequest({
      method: 'POST',
      url: BRIDGE_URL,
      headers: { 'Content-Type': 'application/json' },
      data: payloadStr,
      timeout: 4000,
      onload: (r) => log('sent', payload, '->', r.status),
      onerror: () => log('bridge offline (is usage_bridge.py running?)'),
      ontimeout: () => log('bridge timeout')
    });
  }

  // ---- Hook fetch ---------------------------------------------------------
  const origFetch = window.fetch;
  window.fetch = function (...args) {
    return origFetch.apply(this, args).then((resp) => {
      try {
        const url = (resp && resp.url) || (args[0] && args[0].url) || String(args[0]);
        const ct = resp.headers && resp.headers.get && resp.headers.get('content-type');
        if (ct && ct.includes('application/json')) {
          resp.clone().text().then((t) => maybeHandleJson(url, t)).catch(() => {});
        }
      } catch (e) { /* ignore */ }
      return resp;
    });
  };

  // ---- Hook XMLHttpRequest -----------------------------------------------
  const origOpen = XMLHttpRequest.prototype.open;
  const origSend = XMLHttpRequest.prototype.send;
  XMLHttpRequest.prototype.open = function (method, url, ...rest) {
    this.__url = url;
    return origOpen.call(this, method, url, ...rest);
  };
  XMLHttpRequest.prototype.send = function (...args) {
    this.addEventListener('load', function () {
      try {
        const ct = this.getResponseHeader && this.getResponseHeader('content-type');
        if (ct && ct.includes('application/json')) {
          maybeHandleJson(this.__url || '(xhr)', this.responseText);
        }
      } catch (e) { /* ignore */ }
    });
    return origSend.apply(this, args);
  };

  log('active. Open Settings > Usage at least once so Claude fetches your usage. Bridge:', BRIDGE_URL);
})();
