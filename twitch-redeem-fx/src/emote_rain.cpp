#include "emote_rain.h"
#include "default_emote_data.h"
#include "config.h"
#include "mini_json.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include "win_util.h"
#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <random>
#include <sstream>

namespace trfx {

namespace {

static bool winhttp_request_simple(
    const wchar_t *method,
    const wchar_t *host,
    const std::wstring &path,
    const std::wstring &extra_headers,
    const std::string &body,
    int &out_status,
    std::string &out_resp,
    int timeout_ms = 3000
) {
    out_status = 0;
    out_resp.clear();

    HINTERNET hSession = WinHttpOpen(L"RedeemFX/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    HINTERNET hConnect = WinHttpConnect(hSession, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    HINTERNET hReq = WinHttpOpenRequest(hConnect, method, path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    if (!extra_headers.empty()) {
        WinHttpAddRequestHeaders(hReq, extra_headers.c_str(), static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }

    LPVOID send_ptr = body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char *>(body.data());
    DWORD  send_len = static_cast<DWORD>(body.size());
    BOOL ok = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, send_ptr, send_len, send_len, 0);
    if (ok) ok = WinHttpReceiveResponse(hReq, nullptr);

    if (ok) {
        DWORD status = 0;
        DWORD st_sz = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_sz, WINHTTP_NO_HEADER_INDEX);
        out_status = static_cast<int>(status);

        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
            std::string chunk(avail, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(hReq, chunk.data(), avail, &read) || read == 0) break;
            chunk.resize(read);
            out_resp += chunk;
            if (out_resp.size() > 4 * 1024 * 1024) break;
        }
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok && out_status >= 200 && out_status < 300;
}

static bool winhttp_fetch_url_bytes(const std::string &url, std::string &out_content_type, std::string &out_body) {
    out_content_type.clear();
    out_body.clear();

    std::wstring wurl = utf8_to_wide(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize      = sizeof(uc);
    uc.dwHostNameLength  = static_cast<DWORD>(-1);
    uc.dwUrlPathLength   = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        return false;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTPS || !uc.lpszHostName || uc.dwHostNameLength == 0) {
        return false;
    }

    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path = (uc.lpszUrlPath && uc.dwUrlPathLength > 0)
        ? std::wstring(uc.lpszUrlPath, uc.dwUrlPathLength)
        : std::wstring(L"/");
    if (uc.dwExtraInfoLength > 0 && uc.lpszExtraInfo) {
        path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    INTERNET_PORT port = uc.nPort ? uc.nPort : INTERNET_DEFAULT_HTTPS_PORT;

    HINTERNET hSession = WinHttpOpen(L"RedeemFX/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 5000, 5000, 6000, 12000);

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    BOOL ok = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (ok) ok = WinHttpReceiveResponse(hReq, nullptr);

    DWORD status = 0;
    bool too_large = false;
    std::string ctype = "application/octet-stream";

    if (ok) {
        DWORD st_sz = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_sz, WINHTTP_NO_HEADER_INDEX);

        wchar_t ct_buf[128]{};
        DWORD ct_sz = sizeof(ct_buf);
        if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX, ct_buf, &ct_sz, WINHTTP_NO_HEADER_INDEX) && ct_buf[0]) {
            std::string raw_ct = wide_cstr_to_utf8(ct_buf);
            auto semi = raw_ct.find(';');
            if (semi != std::string::npos) raw_ct.resize(semi);
            raw_ct = trim_ascii(raw_ct);
            if (!raw_ct.empty()) ctype = raw_ct;
        }

        const size_t MAX_EMOTE_BYTES = 8 * 1024 * 1024;
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
            std::string chunk(avail, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(hReq, chunk.data(), avail, &read) || read == 0) break;
            if (out_body.size() + read > MAX_EMOTE_BYTES) {
                too_large = true;
                break;
            }
            out_body.append(chunk.data(), read);
        }
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    if (!ok || too_large || status < 200 || status >= 300 || out_body.empty()) {
        out_body.clear();
        return false;
    }
    out_content_type = ctype;
    return true;
}

static const char *kOverlayHtml = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>RedeemFX Emote Rain</title>
<style>
  html, body {
    margin: 0;
    padding: 0;
    width: 1920px;
    height: 1080px;
    overflow: hidden;
    background: transparent !important;
    pointer-events: none;
  }
  #stage {
    display: block;
    width: 1920px;
    height: 1080px;
  }
</style>
</head>
<body>
<canvas id="stage" width="1920" height="1080"></canvas>
<script>
(function() {
  const PAGE_VERSION = 5;
  const MAX_CACHED_SPRITES = 24;
  const MAX_ATLAS_FRAMES = 24;
  const ATLAS_COLS = 6;
  const MAX_CELL_DIM = 96;

  const drops = [];
  const spriteCache = new Map();
  const inFlightLoads = new Map();
  let canvas = document.getElementById('stage');
  let ctx = canvas.getContext('2d', { alpha: true });
  let rafId = 0;
  let lastTickAt = 0;
  let prevFrameAt = 0;
  let lastActiveAt = Date.now();
  let needsCanvasReset = false;

  function onContextLost(e) {
    if (e && e.preventDefault) e.preventDefault();
    needsCanvasReset = true;
  }

  function onContextRestored() {
    needsCanvasReset = true;
  }

  function bindCanvasEvents(c) {
    c.addEventListener('contextlost', onContextLost, false);
    c.addEventListener('contextrestored', onContextRestored, false);
  }
  bindCanvasEvents(canvas);

  function timeoutRace(p, ms) {
    return Promise.race([
      p,
      new Promise(function(_, reject) {
        setTimeout(function() { reject(new Error('timeout')); }, ms);
      })
    ]);
  }

  function isSpriteInUse(url) {
    for (let i = 0; i < drops.length; i++) {
      if (drops[i].url === url) return true;
    }
    return false;
  }

  function releaseSprite(sprite) {
    if (!sprite) return;
    sprite.disposed = true;
    if (sprite.sheet) {
      sprite.sheet.width = 0;
      sprite.sheet.height = 0;
      sprite.sheet = null;
    }
    sprite.endMs = [];
  }

  function recreateCanvas() {
    needsCanvasReset = false;
    try {
      const fresh = document.createElement('canvas');
      fresh.id = 'stage';
      fresh.width = 1920;
      fresh.height = 1080;
      if (canvas && canvas.parentNode) {
        canvas.parentNode.replaceChild(fresh, canvas);
      }
      canvas = fresh;
      ctx = canvas.getContext('2d', { alpha: true });
      bindCanvasEvents(canvas);
    } catch (e) {}
    drops.length = 0;
    for (const sp of spriteCache.values()) {
      releaseSprite(sp);
    }
    spriteCache.clear();
  }

  function evictOldestUnusedSprite() {
    while (spriteCache.size >= MAX_CACHED_SPRITES) {
      let oldestKey = null;
      let oldestTs = Infinity;
      for (const [k, sp] of spriteCache.entries()) {
        if (isSpriteInUse(k)) continue;
        if (sp.lastUsed < oldestTs) {
          oldestTs = sp.lastUsed;
          oldestKey = k;
        }
      }
      if (!oldestKey) break;
      const victim = spriteCache.get(oldestKey);
      spriteCache.delete(oldestKey);
      releaseSprite(victim);
    }
  }

  function releaseIdleSprites(now) {
    if (drops.length > 0 || spriteCache.size === 0) return;
    if (now - lastActiveAt < 300000) return;
    for (const sp of spriteCache.values()) {
      releaseSprite(sp);
    }
    spriteCache.clear();
  }

  async function decodeWithImageDecoder(buf, mime) {
    if (typeof ImageDecoder !== 'function') return null;
    if (!(await ImageDecoder.isTypeSupported(mime))) return null;

    const decoder = new ImageDecoder({ data: new Uint8Array(buf), type: mime });
    let bgOwned = false;
    try {
      await timeoutRace(decoder.tracks.ready, 2500);
      const track = decoder.tracks.selectedTrack;
      const rawTrackCount = (track && track.frameCount) ? track.frameCount : 1;
      const frameCount = Math.max(1, rawTrackCount);
      const step = Math.max(1, Math.ceil(frameCount / MAX_ATLAS_FRAMES));
      const plannedFrames = Math.max(1, Math.min(MAX_ATLAS_FRAMES, Math.ceil(frameCount / step)));
      const cols = Math.min(plannedFrames, ATLAS_COLS);
      const rows = Math.ceil(plannedFrames / cols);

      const firstDecoded = await timeoutRace(decoder.decode({ frameIndex: 0 }), 1500);
      const vf0 = firstDecoded && firstDecoded.image ? firstDecoded.image : null;
      if (!vf0) return null;

      let sheet = null;
      let sheetCtx = null;
      let cellW = MAX_CELL_DIM;
      let cellH = MAX_CELL_DIM;
      let baseW = 112;
      let baseH = 112;
      const endMs = [];
      let totalMs = 0;

      try {
        baseW = vf0.displayWidth || vf0.codedWidth || 112;
        baseH = vf0.displayHeight || vf0.codedHeight || 112;
        const scale = Math.min(1, MAX_CELL_DIM / Math.max(1, baseW, baseH));
        cellW = Math.max(1, Math.round(baseW * scale));
        cellH = Math.max(1, Math.round(baseH * scale));
        sheet = document.createElement('canvas');
        sheet.width = cols * cellW;
        sheet.height = rows * cellH;
        sheetCtx = sheet.getContext('2d', { alpha: true });
        sheetCtx.clearRect(0, 0, cellW, cellH);
        sheetCtx.drawImage(vf0, 0, 0, cellW, cellH);
        const rawUs0 = (vf0.duration && vf0.duration > 0) ? vf0.duration : 50000;
        const dur0 = Math.min(500, Math.max(30, Math.round(rawUs0 / 1000) * step));
        totalMs = dur0;
        endMs.push(totalMs);
      } finally {
        vf0.close();
      }

      const sprite = {
        sheet: sheet,
        cols: cols,
        cellW: cellW,
        cellH: cellH,
        w: baseW,
        h: baseH,
        endMs: endMs,
        totalMs: Math.max(30, totalMs),
        lastUsed: Date.now(),
        disposed: false
      };

      const isSequentialGif = (mime === 'image/gif' && frameCount <= 96);
      const inc = isSequentialGif ? 1 : step;
      if (frameCount > 1 && plannedFrames > 1) {
        bgOwned = true;
        (async function() {
          let kept = 1;
          try {
            await timeoutRace(decoder.completed, 3000).catch(function() {});
            for (let i = inc; i < frameCount && kept < plannedFrames && !sprite.disposed; i += inc) {
              let decoded = null;
              try {
                decoded = await timeoutRace(decoder.decode({ frameIndex: i }), 1500);
              } catch (e) {
                break;
              }
              const vf = decoded && decoded.image ? decoded.image : null;
              if (!vf) break;
              try {
                if ((!isSequentialGif || (i % step === 0)) && !sprite.disposed && sprite.sheet) {
                  const col = kept % cols;
                  const row = Math.floor(kept / cols);
                  sheetCtx.clearRect(col * cellW, row * cellH, cellW, cellH);
                  sheetCtx.drawImage(vf, col * cellW, row * cellH, cellW, cellH);
                  const rawUs = (vf.duration && vf.duration > 0) ? vf.duration : 50000;
                  const durationMs = Math.min(500, Math.max(30, Math.round(rawUs / 1000) * step));
                  totalMs += durationMs;
                  sprite.endMs.push(totalMs);
                  sprite.totalMs = Math.max(30, totalMs);
                  kept++;
                }
              } finally {
                vf.close();
              }
              if ((i & 1) === 1) {
                await new Promise(function(r) { setTimeout(r, 0); });
              }
            }
          } finally {
            try { decoder.close(); } catch (e) {}
          }
        })();
      }
      return sprite;
    } finally {
      if (!bgOwned) {
        try { decoder.close(); } catch (e) {}
      }
    }
  }

  async function decodeWithImgFallback(buf, mime) {
    const blob = new Blob([buf], { type: mime });
    const objUrl = URL.createObjectURL(blob);
    try {
      const img = new Image();
      await timeoutRace(new Promise(function(resolve, reject) {
        img.onload = function() { resolve(); };
        img.onerror = function() { reject(new Error('img load error')); };
        img.src = objUrl;
      }), 4000);
      const w = img.naturalWidth || 112;
      const h = img.naturalHeight || 112;
      const scale = Math.min(1, MAX_CELL_DIM / Math.max(1, w, h));
      const cellW = Math.max(1, Math.round(w * scale));
      const cellH = Math.max(1, Math.round(h * scale));
      const sheet = document.createElement('canvas');
      sheet.width = cellW;
      sheet.height = cellH;
      const sheetCtx = sheet.getContext('2d', { alpha: true });
      sheetCtx.drawImage(img, 0, 0, cellW, cellH);
      return {
        sheet: sheet,
        cols: 1,
        cellW: cellW,
        cellH: cellH,
        w: w,
        h: h,
        endMs: [1000],
        totalMs: 1000,
        lastUsed: Date.now()
      };
    } finally {
      try { URL.revokeObjectURL(objUrl); } catch (e) {}
    }
  }

  async function loadSprite(url) {
    const cached = spriteCache.get(url);
    if (cached && cached.sheet && cached.endMs && cached.endMs.length > 0) {
      cached.lastUsed = Date.now();
      return cached;
    }
    if (inFlightLoads.has(url)) {
      return inFlightLoads.get(url);
    }

    const job = (async () => {
      const fetchUrl = (url.charAt(0) === '/') ? url : ('/emote-proxy?u=' + encodeURIComponent(url));
      const resp = await fetch(fetchUrl);
      if (!resp.ok) throw new Error('HTTP ' + resp.status);
      const mime = (resp.headers.get('content-type') || 'image/webp').split(';')[0].trim().toLowerCase();
      const buf = await resp.arrayBuffer();

      let sprite = null;
      try {
        sprite = await decodeWithImageDecoder(buf, mime);
      } catch (e) {
        sprite = null;
      }
      if (!sprite) {
        sprite = await decodeWithImgFallback(buf, mime);
      }

      evictOldestUnusedSprite();
      sprite.lastUsed = Date.now();
      spriteCache.set(url, sprite);
      return sprite;
    })();

    inFlightLoads.set(url, job);
    try {
      return await job;
    } finally {
      inFlightLoads.delete(url);
    }
  }

  function pickFrameIndex(sprite, elapsedMs) {
    if (!sprite || !sprite.sheet || !sprite.endMs || sprite.endMs.length === 0) return -1;
    const endMs = sprite.endMs;
    if (endMs.length === 1) return 0;
    const tMod = ((elapsedMs % sprite.totalMs) + sprite.totalMs) % sprite.totalMs;
    for (let i = 0; i < endMs.length; i++) {
      if (tMod < endMs[i]) return i;
    }
    return endMs.length - 1;
  }

  function ensureRafStarted(now) {
    lastActiveAt = now;
    if (lastTickAt === 0 || now - lastTickAt > 120) {
      if (rafId) {
        try { cancelAnimationFrame(rafId); } catch (e) {}
        rafId = 0;
      }
    }
    if (!rafId) {
      rafId = requestAnimationFrame(rafTick);
    }
  }

  function emitParticles(url, sprite, countForUrl, mode, durMs, baseSize, modeCtx) {
    const now = Date.now();
    lastActiveAt = now;
    const spawnSpan = Math.min(durMs * 0.45, 3200);

    for (let i = 0; i < countForUrl; i++) {
      const scaleMult = 0.65 + Math.random() * 0.72;
      const sz = Math.round(baseSize * scaleMult);
      const asp = (sprite.h > 0) ? (sprite.w / sprite.h) : 1.0;
      let dw = sz;
      let dh = sz;
      if (asp >= 1.0) {
        dh = sz / asp;
      } else {
        dw = sz * asp;
      }

      let x0 = 0, y0 = 0, vx0 = 0, vy0 = 0, grav = 500, drag = 0;
      let swayAmp = 0, swayFreq = 0, swayPhase = 0;
      let delay = 0, lifeMs = 6500;
      const rot0 = (Math.random() - 0.5) * 40;
      const rotSpd = (Math.random() - 0.5) * 210;

      if (mode === 'burst') {
        delay = (i < 16) ? (Math.random() * 60) : (Math.random() * 240);
        lifeMs = Math.max(2200, Math.min(durMs + 500, 5200));
        const ang = Math.random() * Math.PI * 2;
        const spd = 420 + Math.random() * 860;
        x0 = modeCtx.bx - dw * 0.5 + (Math.random() - 0.5) * 40;
        y0 = modeCtx.by - dh * 0.5 + (Math.random() - 0.5) * 40;
        vx0 = Math.cos(ang) * spd;
        vy0 = Math.sin(ang) * spd - 220;
        drag = 1.15 + Math.random() * 0.65;
        grav = 380 + Math.random() * 220;
      } else if (mode === 'fountain') {
        delay = (i < 14) ? (Math.random() * 65) : (Math.random() * Math.min(durMs * 0.38, 2200));
        lifeMs = 4200;
        const fx = modeCtx.fountainXs[i % modeCtx.fountainXs.length];
        x0 = fx - dw * 0.5 + (Math.random() - 0.5) * 70;
        y0 = 1040;
        vx0 = (Math.random() - 0.5) * 720;
        vy0 = -(1050 + Math.random() * 540);
        grav = 1150 + Math.random() * 340;
      } else if (mode === 'cannon') {
        delay = (i < 16) ? (Math.random() * 60) : (Math.random() * Math.min(durMs * 0.30, 1600));
        lifeMs = 4200;
        const fromLeft = ((i + modeCtx.cannonBias) & 1) === 0;
        x0 = fromLeft ? 28 : (1892 - dw);
        y0 = 930 + (Math.random() - 0.5) * 90;
        vx0 = (fromLeft ? 1 : -1) * (540 + Math.random() * 680);
        vy0 = -(880 + Math.random() * 540);
        grav = 980 + Math.random() * 340;
      } else if (mode === 'bounce') {
        delay = (i < 14) ? (Math.random() * 60) : (Math.random() * Math.min(durMs * 0.25, 1400));
        lifeMs = Math.max(2600, durMs);
        x0 = 100 + Math.random() * Math.max(100, 1720 - dw);
        y0 = 20 + Math.random() * 280;
        vx0 = (Math.random() < 0.5 ? -1 : 1) * (240 + Math.random() * 440);
        vy0 = -280 + Math.random() * 440;
        grav = 880 + Math.random() * 300;
      } else {
        // Default: classic 'rain' — first wave already entering top edge immediately!
        delay = (i < 10) ? (Math.random() * 80) : (Math.random() * spawnSpan);
        lifeMs = 6500;
        x0 = Math.random() * Math.max(1, 1920 - dw);
        y0 = (i < 10) ? (-dh * (0.35 + Math.random() * 0.45)) : (-dh - 20 - Math.random() * 140);
        vy0 = 320 + Math.random() * 360;
        grav = 440 + Math.random() * 380;
        swayAmp = 28 + Math.random() * 68;
        swayFreq = 1.2 + Math.random() * 2.4;
        swayPhase = Math.random() * Math.PI * 2;
      }

      const startAt = now + delay;
      const killAt = startAt + lifeMs;
      const animEpoch = now + (i % 6) * 140;

      drops.push({
        url: url,
        sprite: sprite,
        mode: mode,
        startAt: startAt, killAt: killAt, animEpoch: animEpoch, lifeMs: lifeMs,
        x0: x0, y0: y0, x: x0, y: y0, vx: vx0, vy: vy0, grav: grav, drag: drag,
        swayAmp: swayAmp, swayFreq: swayFreq, swayPhase: swayPhase,
        rot0: rot0, rotSpd: rotSpd,
        sz: sz, dw: dw, dh: dh, activated: false
      });
    }

    ensureRafStarted(now);
  }

  function spawnBurst(payload) {
    const urls = Array.isArray(payload.urls) ? payload.urls.filter(Boolean) : [];
    if (!urls.length) return;
    const count = Math.max(8, Math.min(180, payload.count || 65));
    const durMs = Math.max(1500, Math.min(25000, payload.duration_ms || 6000));
    const baseSize = Math.max(36, Math.min(220, payload.size || 96));
    const validModes = ['rain', 'burst', 'fountain', 'cannon', 'bounce'];
    const mode = (typeof payload.mode === 'string' && validModes.indexOf(payload.mode) >= 0)
      ? payload.mode
      : 'rain';

    const modeCtx = {
      bx: 420 + Math.random() * 1080,
      by: 240 + Math.random() * 540,
      fountainXs: [
        360 + Math.random() * 380,
        960 + (Math.random() - 0.5) * 260,
        1180 + Math.random() * 380
      ],
      cannonBias: Math.floor(Math.random() * 2)
    };

    const uniqueUrls = Array.from(new Set(urls));
    const perUrlBase = Math.floor(count / uniqueUrls.length);
    const rem = count % uniqueUrls.length;
    for (let u = 0; u < uniqueUrls.length; u++) {
      const targetUrl = uniqueUrls[u];
      const uCount = Math.max(1, perUrlBase + (u < rem ? 1 : 0));
      loadSprite(targetUrl).then(function(sprite) {
        if (sprite && !sprite.disposed) {
          emitParticles(targetUrl, sprite, uCount, mode, durMs, baseSize, modeCtx);
        }
      }).catch(function() {});
    }
  }

  function sweepExpired(now) {
    for (let i = drops.length - 1; i >= 0; i--) {
      if (now >= drops[i].killAt) {
        drops.splice(i, 1);
      }
    }
    if (drops.length === 0 && ctx) {
      ctx.setTransform(1, 0, 0, 1, 0, 0);
      ctx.globalAlpha = 1;
      ctx.clearRect(0, 0, 1920, 1080);
      releaseIdleSprites(now);
    }
  }

  function renderFrame() {
    if (needsCanvasReset || !ctx || (ctx.isContextLost && ctx.isContextLost())) {
      recreateCanvas();
      return;
    }
    const now = Date.now();
    const rawDt = prevFrameAt > 0 ? ((now - prevFrameAt) / 1000) : 0.016;
    const dt = Math.max(0.001, Math.min(0.045, rawDt));
    prevFrameAt = now;
    lastTickAt = now;
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.globalAlpha = 1;
    ctx.clearRect(0, 0, 1920, 1080);

    for (let i = drops.length - 1; i >= 0; i--) {
      const d = drops[i];
      if (now >= d.killAt) {
        drops.splice(i, 1);
        continue;
      }
      if (now < d.startAt) continue;

      const age = (now - d.startAt) / 1000;
      let x = d.x0;
      let y = d.y0;
      let alpha = 1.0;
      let popScale = 1.0;

      if (d.mode === 'burst') {
        const k = d.drag || 1.4;
        const factor = (1.0 - Math.exp(-k * age)) / k;
        x = d.x0 + d.vx * factor;
        y = d.y0 + d.vy * factor + 0.5 * d.grav * age * age;
        if (age < 0.14) popScale = 0.25 + (age / 0.14) * 0.90;
        else if (age < 0.24) popScale = 1.15 - ((age - 0.14) / 0.10) * 0.15;
        const remMs = d.killAt - now;
        if (remMs < 650) alpha = Math.max(0, remMs / 650);
        if (y > 1160 + d.dh || x < -d.dw - 100 || x > 2020 + d.dw) {
          drops.splice(i, 1);
          continue;
        }
      } else if (d.mode === 'fountain' || d.mode === 'cannon') {
        x = d.x0 + d.vx * age;
        y = d.y0 + d.vy * age + 0.5 * d.grav * age * age;
        if (y > 1140 + d.dh && age > 0.35) {
          drops.splice(i, 1);
          continue;
        }
        if (age < 0.10) alpha = age / 0.10;
        const remMs = d.killAt - now;
        if (remMs < 450) alpha = Math.min(alpha, Math.max(0, remMs / 450));
      } else if (d.mode === 'bounce') {
        const stepDt = d.activated ? dt : Math.min(dt, age);
        d.activated = true;
        d.vy += d.grav * stepDt;
        d.x += d.vx * stepDt;
        d.y += d.vy * stepDt;
        if (d.x < 0) {
          d.x = 0;
          d.vx = Math.abs(d.vx) * 0.88;
          d.rotSpd = -d.rotSpd;
        } else if (d.x > 1920 - d.dw) {
          d.x = Math.max(0, 1920 - d.dw);
          d.vx = -Math.abs(d.vx) * 0.88;
          d.rotSpd = -d.rotSpd;
        }
        if (d.y > 1080 - d.dh) {
          d.y = Math.max(0, 1080 - d.dh);
          d.vy = -Math.max(240, Math.abs(d.vy) * 0.76);
          d.rotSpd = -d.rotSpd * 0.9;
        } else if (d.y < 0) {
          d.y = 0;
          d.vy = Math.abs(d.vy) * 0.75;
        }
        x = d.x;
        y = d.y;
        if (age < 0.10) alpha = age / 0.10;
        const remMs = d.killAt - now;
        if (remMs < 650) alpha = Math.min(alpha, Math.max(0, remMs / 650));
      } else {
        y = d.y0 + d.vy * age + 0.5 * d.grav * age * age;
        if (y > 1140 + d.dh) {
          drops.splice(i, 1);
          continue;
        }
        x = d.x0 + Math.sin(age * d.swayFreq + d.swayPhase) * d.swayAmp;
        if (age < 0.12) alpha = age / 0.12;
        if (y > 960) alpha = Math.min(alpha, Math.max(0, 1.0 - (y - 960) / 160));
      }

      if (alpha <= 0.002) continue;

      const fidx = pickFrameIndex(d.sprite, now - d.animEpoch);
      if (fidx < 0 || !d.sprite.sheet) continue;

      const sp = d.sprite;
      const sx = (fidx % sp.cols) * sp.cellW;
      const sy = Math.floor(fidx / sp.cols) * sp.cellH;
      const rotRad = (d.rot0 + d.rotSpd * age) * (Math.PI / 180);
      const cs = Math.cos(rotRad) * popScale;
      const sn = Math.sin(rotRad) * popScale;

      ctx.globalAlpha = alpha;
      ctx.setTransform(cs, sn, -sn, cs, x + d.dw * 0.5, y + d.dh * 0.5);
      ctx.drawImage(sp.sheet, sx, sy, sp.cellW, sp.cellH, -d.dw * 0.5, -d.dh * 0.5, d.dw, d.dh);
    }

    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.globalAlpha = 1;

    if (drops.length > 0) {
      lastActiveAt = now;
    } else {
      prevFrameAt = 0;
      ctx.clearRect(0, 0, 1920, 1080);
    }
  }

  function rafTick() {
    rafId = 0;
    try {
      renderFrame();
    } catch (e) {}

    if (drops.length > 0) {
      rafId = requestAnimationFrame(rafTick);
    }
  }

  // Watchdog recovers dropped rAF callbacks, lost Canvas2D contexts, and frees idle sheets
  setInterval(function() {
    const now = Date.now();
    if (needsCanvasReset || !ctx || (ctx.isContextLost && ctx.isContextLost())) {
      recreateCanvas();
      return;
    }
    sweepExpired(now);
    if (drops.length > 0 && now - lastTickAt > 120) {
      if (rafId) {
        try { cancelAnimationFrame(rafId); } catch (e) {}
        rafId = 0;
      }
      try { renderFrame(); } catch (e) {}
      if (drops.length > 0 && !rafId) {
        rafId = requestAnimationFrame(rafTick);
      }
    }
  }, 50);

  function connect() {
    const es = new EventSource('/events');
    es.onmessage = function(ev) {
      try {
        const data = JSON.parse(ev.data);
        if (data && data.type === 'hello') {
          if (data.v && data.v !== PAGE_VERSION) {
            location.reload();
          }
          return;
        }
        spawnBurst(data);
      } catch (e) {}
    };
    es.onerror = function() {
      es.close();
      setTimeout(connect, 1500);
    };
  }
  connect();
})();
</script>
</body>
</html>
)HTML";

static const char *kBossOverlayHtml = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>RedeemFX Boss Edit Captions</title>
<style>
  html, body {
    margin: 0;
    padding: 0;
    width: 1920px;
    height: 1080px;
    overflow: hidden;
    background: transparent !important;
    pointer-events: none;
  }
  #wrap {
    position: fixed;
    left: 0;
    right: 0;
    bottom: 165px;
    display: flex;
    justify-content: center;
    align-items: center;
    padding: 0 120px;
    opacity: 0;
    transition: opacity 0.22s ease;
  }
  #wrap.visible {
    opacity: 1;
  }
  #line {
    display: flex;
    flex-wrap: wrap;
    justify-content: center;
    align-items: baseline;
    gap: 18px 24px;
    text-align: center;
    font-family: "Google Sans", "Montserrat", "Segoe UI Black", "Arial Black", sans-serif;
    font-weight: 900;
    font-style: italic;
    text-transform: uppercase;
    letter-spacing: 0.02em;
  }
  .word {
    display: inline-block;
    font-size: 92px;
    line-height: 1.05;
    color: #FFFFFF;
    -webkit-text-stroke: 5px #000000;
    paint-order: stroke fill;
    text-shadow:
      0 8px 0 #000000,
      0 14px 28px rgba(0, 0, 0, 0.85);
    transform-origin: center bottom;
  }
  .word.active {
    color: #FFE600;
    text-shadow:
      0 8px 0 #000000,
      0 0 28px rgba(255, 230, 0, 0.72),
      0 14px 32px rgba(0, 0, 0, 0.90);
    animation: capcutPop 0.22s cubic-bezier(0.22, 1.45, 0.36, 1) forwards;
  }
  @keyframes capcutPop {
    0%   { transform: scale(0.58) translateY(18px) rotate(var(--tilt)); }
    65%  { transform: scale(1.20) translateY(-6px) rotate(var(--tilt)); }
    100% { transform: scale(1.06) translateY(0px) rotate(var(--tilt)); }
  }
</style>
</head>
<body>
<div id="wrap"><div id="line"></div></div>
<script>
(function() {
  const wrap = document.getElementById('wrap');
  const line = document.getElementById('line');
  let lastWordKey = '';
  let tiltToggle = 1;

  function renderCaption(payload) {
    if (!payload || payload.active === false) {
      wrap.classList.remove('visible');
      line.innerHTML = '';
      lastWordKey = '';
      return;
    }
    const raw = (payload.text || '').trim();
    if (!raw) {
      wrap.classList.remove('visible');
      line.innerHTML = '';
      lastWordKey = '';
      return;
    }
    const allWords = raw.split(/\s+/).filter(Boolean);
    // CapCut viral style: show the latest 4 words max so text stays huge and punchy!
    const words = allWords.slice(-4);
    const key = words.join(' ').toUpperCase();
    if (key === lastWordKey) return;
    lastWordKey = key;
    tiltToggle = -tiltToggle;

    line.innerHTML = '';
    words.forEach((w, idx) => {
      const span = document.createElement('span');
      const isLast = (idx === words.length - 1);
      span.className = 'word' + (isLast ? ' active' : '');
      span.style.setProperty('--tilt', (tiltToggle * (2.2 + (idx % 2) * 1.4)) + 'deg');
      span.textContent = w;
      line.appendChild(span);
    });
    wrap.classList.add('visible');
  }

  function connect() {
    const es = new EventSource('/boss-events');
    es.onmessage = function(ev) {
      try {
        renderCaption(JSON.parse(ev.data));
      } catch (e) {}
    };
    es.onerror = function() {
      es.close();
      setTimeout(connect, 1500);
    };
  }
  connect();
})();
</script>
</body>
</html>
)HTML";

static bool send_all(SOCKET s, const char *data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int n = send(s, data + sent, static_cast<int>(len - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

} // namespace

EmoteRainService::~EmoteRainService() {
    stop();
}

std::string EmoteRainService::overlay_url() {
    return "http://127.0.0.1:" + std::to_string(EMOTE_RAIN_PORT) + "/emote-rain";
}

std::string EmoteRainService::boss_overlay_url() {
    return "http://127.0.0.1:" + std::to_string(EMOTE_RAIN_PORT) + "/boss-edit";
}

void EmoteRainService::push_boss_caption(const std::string &text, bool is_final, bool active) {
    mini_json::Value obj = mini_json::Value::make_object();
    obj.set("active", mini_json::Value::make_bool(active));
    obj.set("text", mini_json::Value::make_string(text));
    obj.set("final", mini_json::Value::make_bool(is_final));
    broadcast_boss_sse_json(mini_json::dump(obj, false));
}

void EmoteRainService::start(std::function<void(const std::string &)> log_cb, int port) {
    stop();
    {
        std::lock_guard<std::mutex> lk(log_mu_);
        on_log_ = std::move(log_cb);
    }

    WSADATA wsa{};
    wsa_started_ = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);

    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) {
        bound_port_.store(0);
        if (wsa_started_) {
            WSACleanup();
            wsa_started_ = false;
        }
        return;
    }

    int yes = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof(yes));

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons(static_cast<u_short>(port));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(ls, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
        listen(ls, 16) != 0) {
        bound_port_.store(0);
        closesocket(ls);
        if (wsa_started_) {
            WSACleanup();
            wsa_started_ = false;
        }
        return;
    }

    sockaddr_in bound_addr{};
    int bound_len = static_cast<int>(sizeof(bound_addr));
    if (getsockname(ls, reinterpret_cast<sockaddr *>(&bound_addr), &bound_len) == 0) {
        bound_port_.store(static_cast<int>(ntohs(bound_addr.sin_port)));
    } else {
        bound_port_.store(port);
    }

    listen_sock_ = static_cast<uintptr_t>(ls);
    running_.store(true);
    server_thread_ = std::thread(&EmoteRainService::server_loop, this);
}

void EmoteRainService::stop() {
    running_.store(false);

    SOCKET ls = static_cast<SOCKET>(listen_sock_);
    if (ls != INVALID_SOCKET) {
        closesocket(ls);
        listen_sock_ = static_cast<uintptr_t>(INVALID_SOCKET);
    }

    {
        std::lock_guard<std::mutex> lk(sse_mu_);
        for (uintptr_t sv : sse_clients_) {
            closesocket(static_cast<SOCKET>(sv));
        }
        sse_clients_.clear();
        for (uintptr_t sv : boss_sse_clients_) {
            closesocket(static_cast<SOCKET>(sv));
        }
        boss_sse_clients_.clear();
    }

    if (server_thread_.joinable()) {
        server_thread_.join();
    }

    for (int i = 0; i < 300 && active_jobs_.load(std::memory_order_acquire) > 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    bound_port_.store(0);
    if (wsa_started_) {
        WSACleanup();
        wsa_started_ = false;
    }
}

void EmoteRainService::server_loop() {
    auto last_ping = std::chrono::steady_clock::now();

    while (running_.load()) {
        SOCKET ls = static_cast<SOCKET>(listen_sock_);
        if (ls == INVALID_SOCKET) break;

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(ls, &rfds);
        timeval tv{};
        tv.tv_sec  = 0;
        tv.tv_usec = 100000; // 100ms

        int ready = select(0, &rfds, nullptr, nullptr, &tv);
        if (ready > 0 && FD_ISSET(ls, &rfds)) {
            SOCKET cs = accept(ls, nullptr, nullptr);
            if (cs != INVALID_SOCKET) {
                handle_http_client(static_cast<uintptr_t>(cs));
            }
        }

        auto now = std::chrono::steady_clock::now();
        if (now - last_ping >= std::chrono::seconds(15)) {
            last_ping = now;
            std::lock_guard<std::mutex> lk(sse_mu_);
            const char *ping = ": ping\n\n";
            size_t plen = std::strlen(ping);
            auto ping_vec = [&](std::vector<uintptr_t> &vec) {
                for (auto it = vec.begin(); it != vec.end();) {
                    SOCKET s = static_cast<SOCKET>(*it);
                    if (!send_all(s, ping, plen)) {
                        closesocket(s);
                        it = vec.erase(it);
                    } else {
                        ++it;
                    }
                }
            };
            ping_vec(sse_clients_);
            ping_vec(boss_sse_clients_);
        }
    }
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

std::string EmoteRainService::url_decode(const std::string &s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hex_val(s[i + 1]);
            int lo = hex_val(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        } else if (s[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

bool EmoteRainService::is_allowed_emote_url(const std::string &url) {
    if (url.size() < 12 || url.size() > 512) return false;
    for (unsigned char c : url) {
        if (c <= 0x20 || c >= 0x7F) return false;
    }
    return url.rfind("https://cdn.7tv.app/", 0) == 0 ||
           url.rfind("https://cdn.betterttv.net/", 0) == 0 ||
           url.rfind("https://static-cdn.jtvnw.net/", 0) == 0 ||
           url.rfind("https://cdn.frankerfacez.com/", 0) == 0;
}

static void send_simple_status(SOCKET cs, const char *status_line) {
    std::ostringstream oss;
    oss << status_line << "\r\nContent-Length: 0\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n";
    std::string resp = oss.str();
    send_all(cs, resp.data(), resp.size());
}

static void send_proxy_bytes(SOCKET cs, const std::string &ctype, const std::string &body) {
    std::ostringstream oss;
    oss << "HTTP/1.1 200 OK\r\n"
        << "Content-Type: " << ctype << "\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Access-Control-Allow-Origin: *\r\n"
        << "Cache-Control: public, max-age=3600\r\n"
        << "Connection: close\r\n\r\n";
    std::string hdr = oss.str();
    if (send_all(cs, hdr.data(), hdr.size()) && !body.empty()) {
        send_all(cs, body.data(), body.size());
    }
}

void EmoteRainService::serve_emote_proxy_async(uintptr_t sock_val, const std::string &target_url) {
    SOCKET cs = static_cast<SOCKET>(sock_val);
    {
        ProxyCacheEntry cached;
        bool hit = false;
        {
            std::lock_guard<std::mutex> lk(proxy_mu_);
            auto it = proxy_cache_.find(target_url);
            if (it != proxy_cache_.end()) {
                cached = it->second;
                hit = true;
            }
        }
        if (hit) {
            send_proxy_bytes(cs, cached.content_type, cached.body);
            closesocket(cs);
            return;
        }
    }

    if (!running_.load()) {
        closesocket(cs);
        return;
    }

    active_jobs_.fetch_add(1, std::memory_order_acq_rel);
    std::thread([this, sock_val, target_url]() {
        struct Guard {
            std::atomic<int> &c;
            ~Guard() { c.fetch_sub(1, std::memory_order_acq_rel); }
        } g{ active_jobs_ };

        SOCKET s = static_cast<SOCKET>(sock_val);
        if (!running_.load()) {
            closesocket(s);
            return;
        }

        std::string ctype, body;
        if (winhttp_fetch_url_bytes(target_url, ctype, body)) {
            {
                std::lock_guard<std::mutex> lk(proxy_mu_);
                if (proxy_cache_.find(target_url) == proxy_cache_.end()) {
                    while (proxy_order_.size() >= 24) {
                        proxy_cache_.erase(proxy_order_.front());
                        proxy_order_.erase(proxy_order_.begin());
                    }
                    proxy_cache_[target_url] = ProxyCacheEntry{ctype, body};
                    proxy_order_.push_back(target_url);
                }
            }
            send_proxy_bytes(s, ctype, body);
        } else {
            send_simple_status(s, "HTTP/1.1 502 Bad Gateway");
        }
        closesocket(s);
    }).detach();
}

void EmoteRainService::handle_http_client(uintptr_t sock_val) {
    SOCKET cs = static_cast<SOCKET>(sock_val);
    DWORD timeout_ms = 2000;
    setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&timeout_ms), sizeof(timeout_ms));

    char buf[4096]{};
    int n = recv(cs, buf, sizeof(buf) - 1, 0);
    if (n <= 0) {
        closesocket(cs);
        return;
    }

    std::string req(buf, static_cast<size_t>(n));
    size_t line_end = req.find("\r\n");
    std::string first_line = (line_end != std::string::npos) ? req.substr(0, line_end) : req;

    std::string method, target;
    {
        std::istringstream ls(first_line);
        ls >> method >> target;
    }

    if (method == "GET" && (target == "/events" || target.rfind("/events?", 0) == 0 ||
                            target == "/boss-events" || target.rfind("/boss-events?", 0) == 0)) {
        bool is_boss = (target.rfind("/boss-events", 0) == 0);
        const char *hdr = is_boss
            ? "HTTP/1.1 200 OK\r\n"
              "Content-Type: text/event-stream\r\n"
              "Cache-Control: no-cache\r\n"
              "Connection: keep-alive\r\n"
              "Access-Control-Allow-Origin: *\r\n\r\n"
              ": connected\n\n"
            : "HTTP/1.1 200 OK\r\n"
              "Content-Type: text/event-stream\r\n"
              "Cache-Control: no-cache\r\n"
              "Connection: keep-alive\r\n"
              "Access-Control-Allow-Origin: *\r\n\r\n"
              ": connected\ndata: {\"type\":\"hello\",\"v\":5}\n\n";
        if (send_all(cs, hdr, std::strlen(hdr))) {
            std::lock_guard<std::mutex> lk(sse_mu_);
            if (is_boss) boss_sse_clients_.push_back(sock_val);
            else sse_clients_.push_back(sock_val);
            return; // Keep socket open for SSE pushes
        }
        closesocket(cs);
        return;
    }

    if (method == "GET" && target.rfind("/emote-proxy?", 0) == 0) {
        std::string query = target.substr(std::strlen("/emote-proxy?"));
        std::string raw_u;
        size_t pos = 0;
        while (pos < query.size()) {
            size_t amp = query.find('&', pos);
            std::string part = (amp == std::string::npos) ? query.substr(pos) : query.substr(pos, amp - pos);
            if (part.rfind("u=", 0) == 0) {
                raw_u = part.substr(2);
                break;
            }
            if (amp == std::string::npos) break;
            pos = amp + 1;
        }
        std::string decoded = url_decode(raw_u);
        if (!is_allowed_emote_url(decoded)) {
            send_simple_status(cs, "HTTP/1.1 400 Bad Request");
            closesocket(cs);
            return;
        }
        serve_emote_proxy_async(sock_val, decoded);
        return;
    }

    if (method == "GET" && (target == "/default-emote.png" || target.rfind("/default-emote.png?", 0) == 0)) {
        send_proxy_bytes(
            cs,
            "image/png",
            std::string(reinterpret_cast<const char *>(kDefaultEmotePng), sizeof(kDefaultEmotePng))
        );
        closesocket(cs);
        return;
    }

    if (method == "GET" && target == "/favicon.ico") {
        send_simple_status(cs, "HTTP/1.1 204 No Content");
        closesocket(cs);
        return;
    }

    if (method == "GET" && (target == "/boss-edit" || target.rfind("/boss-edit?", 0) == 0 ||
                            target == "/emote-rain" || target.rfind("/emote-rain?", 0) == 0 ||
                            target == "/")) {
        std::string body = (target.rfind("/boss-edit", 0) == 0) ? std::string(kBossOverlayHtml) : std::string(kOverlayHtml);
        std::ostringstream oss;
        oss << "HTTP/1.1 200 OK\r\n"
            << "Content-Type: text/html; charset=utf-8\r\n"
            << "Cache-Control: no-store\r\n"
            << "Content-Length: " << body.size() << "\r\n"
            << "Connection: close\r\n\r\n"
            << body;
        std::string resp = oss.str();
        send_all(cs, resp.data(), resp.size());
        closesocket(cs);
        return;
    }

    send_simple_status(cs, "HTTP/1.1 404 Not Found");
    closesocket(cs);
}

void EmoteRainService::broadcast_sse_json(const std::string &json_payload) {
    std::string frame = "data: " + json_payload + "\n\n";
    std::lock_guard<std::mutex> lk(sse_mu_);
    for (auto it = sse_clients_.begin(); it != sse_clients_.end();) {
        SOCKET s = static_cast<SOCKET>(*it);
        if (!send_all(s, frame.data(), frame.size())) {
            closesocket(s);
            it = sse_clients_.erase(it);
        } else {
            ++it;
        }
    }
}

void EmoteRainService::broadcast_boss_sse_json(const std::string &json_payload) {
    std::string frame = "data: " + json_payload + "\n\n";
    std::lock_guard<std::mutex> lk(sse_mu_);
    for (auto it = boss_sse_clients_.begin(); it != boss_sse_clients_.end();) {
        SOCKET s = static_cast<SOCKET>(*it);
        if (!send_all(s, frame.data(), frame.size())) {
            closesocket(s);
            it = boss_sse_clients_.erase(it);
        } else {
            ++it;
        }
    }
}

std::vector<std::string> EmoteRainService::tokenize_emote_input(const std::string &text) {
    std::vector<std::string> tokens;
    std::istringstream iss(text);
    std::string tok;
    while (iss >> tok) {
        // Trim wrapping quotes/commas while preserving emote characters like :tf:
        while (!tok.empty() && (tok.front() == '"' || tok.front() == '\'' || tok.front() == ',')) tok.erase(tok.begin());
        while (!tok.empty() && (tok.back() == '"' || tok.back() == '\'' || tok.back() == ',')) tok.pop_back();
        if (!tok.empty()) tokens.push_back(tok);
        if (tokens.size() >= 12) break;
    }
    return tokens;
}

void EmoteRainService::ensure_caches_loaded(
    const std::string &broadcaster_id,
    const std::string &client_id,
    const std::string &access_token
) {
    std::lock_guard<std::mutex> fetch_lk(fetch_mu_);
    auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lk(cache_mu_);
        bool same_channel = (broadcaster_id == cached_broadcaster_id_);
        bool fresh = global_loaded_ && same_channel && (now - last_refresh_ < std::chrono::minutes(15));
        if (fresh) return;
    }

    struct EmoteEntry {
        std::string name;
        std::string url;
        bool to_sample = false;
    };

    std::vector<EmoteEntry> chan_7tv, chan_bttv, chan_twitch;
    std::vector<EmoteEntry> glob_7tv, glob_bttv, glob_twitch;
    std::vector<std::thread> workers;

    if (!broadcaster_id.empty()) {
        workers.emplace_back([&, broadcaster_id]() {
            int st = 0;
            std::string resp;
            if (winhttp_request_simple(L"GET", L"7tv.io", L"/v3/users/twitch/" + utf8_to_wide(broadcaster_id), L"", "", st, resp, 3000)) {
                mini_json::Value root;
                if (mini_json::parse(resp, root) && root.is_object()) {
                    const mini_json::Value *eset = root.get("emote_set");
                    const mini_json::Value *arr  = (eset && eset->is_object()) ? eset->get("emotes") : nullptr;
                    if (arr && arr->is_array()) {
                        for (const auto &e : arr->arr) {
                            std::string name = e.get_string("name");
                            std::string id   = e.get_string("id");
                            if (!name.empty() && !id.empty()) {
                                chan_7tv.push_back({name, "https://cdn.7tv.app/emote/" + id + "/2x.webp", true});
                            }
                        }
                    }
                }
            }
        });

        workers.emplace_back([&, broadcaster_id]() {
            int st = 0;
            std::string resp;
            if (winhttp_request_simple(L"GET", L"api.betterttv.net", L"/3/cached/users/twitch/" + utf8_to_wide(broadcaster_id), L"", "", st, resp, 3000)) {
                mini_json::Value root;
                if (mini_json::parse(resp, root) && root.is_object()) {
                    const char *keys[] = {"channelEmotes", "sharedEmotes"};
                    for (const char *k : keys) {
                        const mini_json::Value *arr = root.get(k);
                        if (arr && arr->is_array()) {
                            for (const auto &e : arr->arr) {
                                std::string code = e.get_string("code");
                                std::string id   = e.get_string("id");
                                if (!code.empty() && !id.empty()) {
                                    chan_bttv.push_back({code, "https://cdn.betterttv.net/emote/" + id + "/2x.webp", true});
                                }
                            }
                        }
                    }
                }
            }
        });

        if (!client_id.empty() && !access_token.empty()) {
            workers.emplace_back([&, broadcaster_id, client_id, access_token]() {
                int st = 0;
                std::string resp;
                std::wstring hdr = L"Authorization: Bearer " + utf8_to_wide(access_token) +
                                   L"\r\nClient-Id: " + utf8_to_wide(client_id);
                if (winhttp_request_simple(L"GET", L"api.twitch.tv", L"/helix/chat/emotes?broadcaster_id=" + utf8_to_wide(broadcaster_id), hdr, "", st, resp, 3000)) {
                    mini_json::Value root;
                    if (mini_json::parse(resp, root) && root.is_object()) {
                        const mini_json::Value *arr = root.get("data");
                        if (arr && arr->is_array()) {
                            for (const auto &e : arr->arr) {
                                std::string name = e.get_string("name");
                                std::string id   = e.get_string("id");
                                if (!name.empty() && !id.empty()) {
                                    chan_twitch.push_back({name, "https://static-cdn.jtvnw.net/emoticons/v2/" + id + "/default/dark/2.0", true});
                                }
                            }
                        }
                    }
                }
            });
        }
    }

    workers.emplace_back([&]() {
        int st = 0;
        std::string resp;
        if (winhttp_request_simple(L"GET", L"7tv.io", L"/v3/emote-sets/global", L"", "", st, resp, 3000)) {
            mini_json::Value root;
            if (mini_json::parse(resp, root) && root.is_object()) {
                const mini_json::Value *arr = root.get("emotes");
                if (arr && arr->is_array()) {
                    for (const auto &e : arr->arr) {
                        std::string name = e.get_string("name");
                        std::string id   = e.get_string("id");
                        if (!name.empty() && !id.empty()) {
                            glob_7tv.push_back({name, "https://cdn.7tv.app/emote/" + id + "/2x.webp", true});
                        }
                    }
                }
            }
        }
    });

    workers.emplace_back([&]() {
        int st = 0;
        std::string resp;
        if (winhttp_request_simple(L"GET", L"api.betterttv.net", L"/3/cached/emotes/global", L"", "", st, resp, 3000)) {
            mini_json::Value arr;
            if (mini_json::parse(resp, arr) && arr.is_array()) {
                for (const auto &e : arr.arr) {
                    std::string code = e.get_string("code");
                    std::string id   = e.get_string("id");
                    if (!code.empty() && !id.empty()) {
                        glob_bttv.push_back({code, "https://cdn.betterttv.net/emote/" + id + "/2x.webp", true});
                    }
                }
            }
        }
    });

    if (!client_id.empty() && !access_token.empty()) {
        workers.emplace_back([&, client_id, access_token]() {
            int st = 0;
            std::string resp;
            std::wstring hdr = L"Authorization: Bearer " + utf8_to_wide(access_token) +
                               L"\r\nClient-Id: " + utf8_to_wide(client_id);
            if (winhttp_request_simple(L"GET", L"api.twitch.tv", L"/helix/chat/emotes/global", hdr, "", st, resp, 3000)) {
                mini_json::Value root;
                if (mini_json::parse(resp, root) && root.is_object()) {
                    const mini_json::Value *arr = root.get("data");
                    if (arr && arr->is_array()) {
                        for (const auto &e : arr->arr) {
                            std::string name = e.get_string("name");
                            std::string id   = e.get_string("id");
                            if (!name.empty() && !id.empty()) {
                                glob_twitch.push_back({name, "https://static-cdn.jtvnw.net/emoticons/v2/" + id + "/default/dark/2.0", false});
                            }
                        }
                    }
                }
            }
        });
    }

    for (auto &th : workers) {
        if (th.joinable()) th.join();
    }

    std::unordered_map<std::string, std::string> exact;
    std::unordered_map<std::string, std::string> lower;
    std::vector<std::string> samples;

    auto add_emote = [&](const std::string &name, const std::string &url, bool to_sample) {
        if (name.empty() || url.empty()) return;
        if (exact.find(name) == exact.end()) {
            exact[name] = url;
            if (to_sample && samples.size() < 40) samples.push_back(url);
        }
        std::string lo = to_lower_ascii(name);
        if (lower.find(lo) == lower.end()) {
            lower[lo] = url;
        }
    };

    for (const auto &e : chan_7tv)    add_emote(e.name, e.url, true);
    for (const auto &e : chan_bttv)   add_emote(e.name, e.url, true);
    for (const auto &e : chan_twitch) add_emote(e.name, e.url, true);
    for (const auto &e : glob_7tv)    add_emote(e.name, e.url, samples.size() < 10);
    for (const auto &e : glob_bttv)   add_emote(e.name, e.url, samples.size() < 15);
    for (const auto &e : glob_twitch) add_emote(e.name, e.url, false);

    {
        std::lock_guard<std::mutex> lk(cache_mu_);
        exact_map_             = std::move(exact);
        lower_map_             = std::move(lower);
        sample_pool_           = std::move(samples);
        cached_broadcaster_id_ = broadcaster_id;
        global_loaded_         = true;
        last_refresh_          = std::chrono::steady_clock::now();
    }
}

bool EmoteRainService::search_7tv_gql_emote(const std::string &token, std::string &out_url, std::string &out_name) {
    if (token.size() < 2 || token.size() > 48) return false;

    mini_json::Value sort_obj = mini_json::Value::make_object();
    sort_obj.set("value", mini_json::Value::make_string("popularity"));
    sort_obj.set("order", mini_json::Value::make_string("DESCENDING"));

    mini_json::Value vars = mini_json::Value::make_object();
    vars.set("query", mini_json::Value::make_string(token));
    vars.set("limit", mini_json::Value::make_number(8));
    vars.set("page", mini_json::Value::make_number(1));
    vars.set("sort", std::move(sort_obj));
    vars.set("filter", mini_json::Value::make_object());

    mini_json::Value body_obj = mini_json::Value::make_object();
    body_obj.set("operationName", mini_json::Value::make_string("SearchEmotes"));
    body_obj.set("variables", std::move(vars));
    body_obj.set("query", mini_json::Value::make_string(
        "query SearchEmotes($query: String!, $page: Int, $sort: Sort, $limit: Int, $filter: EmoteSearchFilter) "
        "{ emotes(query: $query, page: $page, sort: $sort, limit: $limit, filter: $filter) { items { id name } } }"
    ));

    int st = 0;
    std::string resp;
    if (!winhttp_request_simple(L"POST", L"7tv.io", L"/v3/gql", L"Content-Type: application/json", mini_json::dump(body_obj, false), st, resp, 2500)) {
        return false;
    }

    mini_json::Value root;
    if (!mini_json::parse(resp, root) || !root.is_object()) return false;
    const mini_json::Value *data   = root.get("data");
    const mini_json::Value *emotes = (data && data->is_object()) ? data->get("emotes") : nullptr;
    const mini_json::Value *items  = (emotes && emotes->is_object()) ? emotes->get("items") : nullptr;
    if (!items || !items->is_array() || items->arr.empty()) return false;

    std::string want_lo = to_lower_ascii(token);
    std::string best_id, best_name;
    // Prefer exact case-insensitive name match; otherwise take #1 most popular 7TV hit
    for (const auto &it : items->arr) {
        std::string id   = it.get_string("id");
        std::string name = it.get_string("name");
        if (id.empty()) continue;
        if (best_id.empty()) {
            best_id   = id;
            best_name = name;
        }
        if (to_lower_ascii(name) == want_lo) {
            best_id   = id;
            best_name = name;
            break;
        }
    }
    if (best_id.empty()) return false;

    out_url  = "https://cdn.7tv.app/emote/" + best_id + "/2x.webp";
    out_name = best_name;

    // Cache the live 7TV hit for instant future redeems
    {
        std::lock_guard<std::mutex> lk(cache_mu_);
        exact_map_[best_name] = out_url;
        lower_map_[to_lower_ascii(best_name)] = out_url;
    }
    return true;
}

std::string EmoteRainService::pick_animation_mode(const std::string &last_mode) {
    static const char *kModes[] = { "rain", "burst", "fountain", "cannon", "bounce" };
    constexpr size_t kModeCount = sizeof(kModes) / sizeof(kModes[0]);
    std::vector<std::string> choices;
    choices.reserve(kModeCount);
    for (size_t i = 0; i < kModeCount; ++i) {
        if (last_mode != kModes[i]) {
            choices.emplace_back(kModes[i]);
        }
    }
    if (choices.empty()) return "rain";
    static thread_local std::mt19937 rng{ std::random_device{}() };
    std::uniform_int_distribution<size_t> dist(0, choices.size() - 1);
    return choices[dist(rng)];
}

std::vector<std::string> EmoteRainService::resolve_emote_urls_sync(
    const std::string &viewer_text,
    const std::string &broadcaster_id,
    const std::string &client_id,
    const std::string &access_token,
    std::vector<std::string> *out_matched_names
) {
    if (trim_ascii(viewer_text) == "/default-emote.png") {
        if (out_matched_names) out_matched_names->push_back("Default Emote");
        return { "/default-emote.png" };
    }

    bool loaded = false;
    bool stale  = false;
    bool channel_changed = false;
    {
        std::lock_guard<std::mutex> lk(cache_mu_);
        loaded = global_loaded_;
        channel_changed = (!broadcaster_id.empty() && broadcaster_id != cached_broadcaster_id_);
        stale = loaded && (std::chrono::steady_clock::now() - last_refresh_ >= std::chrono::minutes(15));
    }
    if (!loaded || channel_changed) {
        ensure_caches_loaded(broadcaster_id, client_id, access_token);
    } else if (stale) {
        refresh_caches_async(broadcaster_id, client_id, access_token);
    }

    std::vector<std::string> tokens = tokenize_emote_input(viewer_text);
    std::vector<std::string> urls;
    auto push_unique = [&](const std::string &u, const std::string &label) {
        if (u.empty()) return;
        if (std::find(urls.begin(), urls.end(), u) == urls.end()) {
            urls.push_back(u);
            if (out_matched_names) out_matched_names->push_back(label);
        }
    };

    // Pass 1: Match against cached Channel + Global (7TV -> BTTV -> Twitch)
    std::vector<std::string> unmatched;
    {
        std::lock_guard<std::mutex> lk(cache_mu_);
        for (const auto &tok : tokens) {
            if (is_allowed_emote_url(tok)) {
                push_unique(tok, "URL");
                continue;
            }
            auto it = exact_map_.find(tok);
            if (it != exact_map_.end()) {
                push_unique(it->second, tok);
                continue;
            }
            auto it2 = lower_map_.find(to_lower_ascii(tok));
            if (it2 != lower_map_.end()) {
                push_unique(it2->second, tok);
                continue;
            }
            unmatched.push_back(tok);
            if (urls.size() >= 6) break;
        }
    }

    // Pass 2: Live-search 7TV popularity catalog in parallel for up to 2 unmatched tokens
    if (!unmatched.empty() && urls.size() < 6) {
        std::vector<std::string> candidates;
        for (const auto &tok : unmatched) {
            if (tok.size() >= 2) {
                candidates.push_back(tok);
                if (candidates.size() >= 2) break;
            }
        }
        if (candidates.size() == 1) {
            std::string u, name;
            if (search_7tv_gql_emote(candidates[0], u, name)) {
                push_unique(u, name);
            }
        } else if (candidates.size() == 2) {
            std::string u0, n0, u1, n1;
            bool ok0 = false, ok1 = false;
            std::thread t1([&]() { ok1 = search_7tv_gql_emote(candidates[1], u1, n1); });
            ok0 = search_7tv_gql_emote(candidates[0], u0, n0);
            if (t1.joinable()) t1.join();
            if (ok0 && urls.size() < 6) push_unique(u0, n0);
            if (ok1 && urls.size() < 6) push_unique(u1, n1);
        }
    }

    // Fallback: if viewer text was empty or had no valid emote, pick from channel/global pool or default
    if (urls.empty()) {
        std::string fallback_u;
        {
            std::lock_guard<std::mutex> lk(cache_mu_);
            if (!sample_pool_.empty()) {
                static thread_local std::mt19937 rng{ std::random_device{}() };
                std::uniform_int_distribution<size_t> dist(0, sample_pool_.size() - 1);
                fallback_u = sample_pool_[dist(rng)];
            }
        }
        if (!fallback_u.empty()) {
            push_unique(fallback_u, "random emote");
        } else {
            push_unique("/default-emote.png", "Default Emote");
        }
    }

    return urls;
}

void EmoteRainService::refresh_caches_async(
    const std::string &broadcaster_id,
    const std::string &client_id,
    const std::string &access_token
) {
    if (refresh_in_flight_.exchange(true, std::memory_order_acq_rel)) return;
    active_jobs_.fetch_add(1, std::memory_order_acq_rel);
    std::thread([this, broadcaster_id, client_id, access_token]() {
        struct Guard {
            std::atomic<int> &c;
            std::atomic<bool> &inflight;
            ~Guard() {
                inflight.store(false, std::memory_order_release);
                c.fetch_sub(1, std::memory_order_acq_rel);
            }
        } g{ active_jobs_, refresh_in_flight_ };
        if (!running_.load()) return;
        ensure_caches_loaded(broadcaster_id, client_id, access_token);
    }).detach();
}

void EmoteRainService::trigger_rain_async(
    const std::string &viewer_text,
    const std::string &broadcaster_id,
    const std::string &client_id,
    const std::string &access_token,
    int emote_count,
    double duration_sec,
    int emote_size_px
) {
    active_jobs_.fetch_add(1, std::memory_order_acq_rel);
    std::thread([this, viewer_text, broadcaster_id, client_id, access_token, emote_count, duration_sec, emote_size_px]() {
        struct Guard {
            std::atomic<int> &c;
            ~Guard() { c.fetch_sub(1, std::memory_order_acq_rel); }
        } g{ active_jobs_ };
        if (!running_.load()) return;

        std::vector<std::string> matched;
        std::vector<std::string> urls = resolve_emote_urls_sync(viewer_text, broadcaster_id, client_id, access_token, &matched);
        if (!running_.load() || urls.empty()) return;

        std::string mode;
        {
            std::lock_guard<std::mutex> lk(mode_mu_);
            mode = pick_animation_mode(last_rain_mode_);
            last_rain_mode_ = mode;
        }

        mini_json::Value arr = mini_json::Value::make_array();
        for (const auto &u : urls) arr.push_back(mini_json::Value::make_string(u));

        mini_json::Value payload = mini_json::Value::make_object();
        payload.set("urls", std::move(arr));
        payload.set("mode", mini_json::Value::make_string(mode));
        payload.set("count", mini_json::Value::make_number((std::clamp)(emote_count, 10, 180)));
        payload.set("duration_ms", mini_json::Value::make_number((std::clamp)(duration_sec, 1.5, 25.0) * 1000.0));
        payload.set("size", mini_json::Value::make_number((std::clamp)(emote_size_px, 40, 200)));

        broadcast_sse_json(mini_json::dump(payload, false));

        std::function<void(const std::string &)> cb;
        {
            std::lock_guard<std::mutex> lk(log_mu_);
            cb = on_log_;
        }
        if (cb) {
            std::string names;
            for (size_t i = 0; i < matched.size(); ++i) {
                if (i > 0) names += ", ";
                names += matched[i];
            }
            cb("Emote Rain (" + mode + "): " + std::to_string(emote_count) + "x [" + names + "]!");
        }
    }).detach();
}

} // namespace trfx
