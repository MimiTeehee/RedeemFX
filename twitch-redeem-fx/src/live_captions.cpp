#include "live_captions.h"
#include "config.h"
#include "mini_json.h"
#include "win_util.h"

#include <mmsystem.h>
#include <winhttp.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace trfx {

namespace {

constexpr int WHISPER_PORT       = 47892;
constexpr int SAMPLE_RATE        = 16000;
constexpr int CHUNK_MS           = 100;
constexpr int CHUNK_SAMPLES      = (SAMPLE_RATE * CHUNK_MS) / 1000; // 1600 samples = 100ms
constexpr int NUM_WAVE_BUFS      = 8;

static fs::path find_whisper_dir() {
    std::error_code ec;
    fs::path d = get_plugin_data_dir() / L"whisper";
    if (fs::exists(d / L"whisper-server.exe", ec) && fs::exists(d / L"ggml-base.en-q5_1.bin", ec)) {
        return d;
    }
    return {};
}

static bool whisper_ping_localhost() {
    HINTERNET hSess = WinHttpOpen(L"RedeemFX/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return false;
    WinHttpSetTimeouts(hSess, 400, 400, 500, 500);
    HINTERNET hConn = WinHttpConnect(hSess, L"127.0.0.1", static_cast<INTERNET_PORT>(WHISPER_PORT), 0);
    bool ok = false;
    if (hConn) {
        HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", L"/", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
        if (hReq) {
            if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(hReq, nullptr)) {
                ok = true;
            }
            WinHttpCloseHandle(hReq);
        }
        WinHttpCloseHandle(hConn);
    }
    WinHttpCloseHandle(hSess);
    return ok;
}

static std::string build_wav_bytes(const std::vector<int16_t> &pcm) {
    uint32_t data_bytes = static_cast<uint32_t>(pcm.size() * sizeof(int16_t));
    uint32_t riff_size  = 36 + data_bytes;
    uint32_t fmt_size   = 16;
    uint16_t audio_fmt  = 1; // PCM
    uint16_t channels   = 1;
    uint32_t sr         = SAMPLE_RATE;
    uint32_t byte_rate  = SAMPLE_RATE * sizeof(int16_t);
    uint16_t block_aln  = sizeof(int16_t);
    uint16_t bps        = 16;

    std::string out;
    out.reserve(44 + data_bytes);
    auto put = [&](const void *p, size_t n) { out.append(reinterpret_cast<const char *>(p), n); };
    put("RIFF", 4); put(&riff_size, 4);
    put("WAVE", 4);
    put("fmt ", 4); put(&fmt_size, 4);
    put(&audio_fmt, 2); put(&channels, 2); put(&sr, 4); put(&byte_rate, 4); put(&block_aln, 2); put(&bps, 2);
    put("data", 4); put(&data_bytes, 4);
    if (data_bytes > 0) put(pcm.data(), data_bytes);
    return out;
}

static std::string clean_whisper_text(const std::string &raw) {
    // Strip bracketed/parenthesized Whisper non-speech tags like [BLANK_AUDIO], (music), [inaudible]
    std::string stripped;
    int depth_sq = 0, depth_pr = 0, depth_ast = 0;
    for (char c : raw) {
        if (c == '[') { ++depth_sq; continue; }
        if (c == ']' && depth_sq > 0) { --depth_sq; continue; }
        if (c == '(') { ++depth_pr; continue; }
        if (c == ')' && depth_pr > 0) { --depth_pr; continue; }
        if (c == '*') { depth_ast = 1 - depth_ast; continue; }
        if (depth_sq > 0 || depth_pr > 0 || depth_ast > 0) continue;
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        stripped.push_back(c);
    }

    // Collapse multiple spaces
    std::string collapsed;
    bool prev_sp = true;
    for (char c : stripped) {
        if (c == ' ') {
            if (!prev_sp) collapsed.push_back(' ');
            prev_sp = true;
        } else {
            collapsed.push_back(c);
            prev_sp = false;
        }
    }
    while (!collapsed.empty() && collapsed.back() == ' ') collapsed.pop_back();

    // Filter out common Whisper silence hallucinations
    std::string lo = to_lower_ascii(collapsed);
    while (!lo.empty() && (lo.back() == '.' || lo.back() == '!' || lo.back() == '?' || lo.back() == ',')) lo.pop_back();
    if (lo.empty() || lo == "you" || lo == "thank you" || lo == "thanks for watching" ||
        lo == "bye" || lo == "subtitles by" || lo == "silence" || lo == "music" ||
        lo == "blank_audio" || lo == "hmm" || lo == "uh") {
        return "";
    }
    return collapsed;
}

static bool whisper_transcribe_pcm(const std::vector<int16_t> &pcm, std::string &out_text) {
    out_text.clear();
    if (pcm.size() < 4000) return false; // < 250ms too short

    std::string wav = build_wav_bytes(pcm);
    const std::string bd = "----RedeemFXWhisperBoundary7a9c";

    std::string body;
    body.reserve(wav.size() + 512);
    body += "--" + bd + "\r\n";
    body += "Content-Disposition: form-data; name=\"file\"; filename=\"speech.wav\"\r\n";
    body += "Content-Type: audio/wav\r\n\r\n";
    body += wav;
    body += "\r\n--" + bd + "\r\n";
    body += "Content-Disposition: form-data; name=\"response_format\"\r\n\r\njson\r\n";
    body += "--" + bd + "\r\n";
    body += "Content-Disposition: form-data; name=\"temperature\"\r\n\r\n0.0\r\n";
    body += "--" + bd + "\r\n";
    body += "Content-Disposition: form-data; name=\"no_speech_thold\"\r\n\r\n0.65\r\n";
    body += "--" + bd + "--\r\n";

    HINTERNET hSess = WinHttpOpen(L"RedeemFX/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return false;
    WinHttpSetTimeouts(hSess, 2000, 2000, 4000, 4000);

    HINTERNET hConn = WinHttpConnect(hSess, L"127.0.0.1", static_cast<INTERNET_PORT>(WHISPER_PORT), 0);
    if (!hConn) { WinHttpCloseHandle(hSess); return false; }

    HINTERNET hReq = WinHttpOpenRequest(hConn, L"POST", L"/inference", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return false; }

    std::wstring hdr = L"Content-Type: multipart/form-data; boundary=----RedeemFXWhisperBoundary7a9c";
    WinHttpAddRequestHeaders(hReq, hdr.c_str(), static_cast<DWORD>(-1L), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

    BOOL ok = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, body.data(), static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0);
    if (ok) ok = WinHttpReceiveResponse(hReq, nullptr);

    std::string resp;
    if (ok) {
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
            std::string chunk(avail, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(hReq, chunk.data(), avail, &read) || read == 0) break;
            chunk.resize(read);
            resp += chunk;
        }
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);

    if (!ok || resp.empty()) return false;
    mini_json::Value root;
    if (!mini_json::parse(resp, root) || !root.is_object()) return false;
    out_text = clean_whisper_text(root.get_string("text"));
    return !out_text.empty();
}

static UINT resolve_wavein_device_id(const std::string &wanted_name, std::string &out_label) {
    out_label = "Default Windows Mic";
    if (wanted_name.empty()) return WAVE_MAPPER;

    UINT n = waveInGetNumDevs();
    std::string want_lo = to_lower_ascii(trim_ascii(wanted_name));
    UINT partial_id = WAVE_MAPPER;
    std::string partial_lbl;

    for (UINT i = 0; i < n; ++i) {
        WAVEINCAPSW caps{};
        if (waveInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            std::string name = wide_cstr_to_utf8(caps.szPname);
            std::string lo   = to_lower_ascii(trim_ascii(name));
            if (lo == want_lo) {
                out_label = name;
                return i;
            }
            if (partial_id == WAVE_MAPPER && !want_lo.empty() &&
                (lo.find(want_lo) != std::string::npos || want_lo.find(lo) != std::string::npos)) {
                partial_id  = i;
                partial_lbl = name;
            }
        }
    }
    if (partial_id != WAVE_MAPPER) {
        out_label = partial_lbl;
        return partial_id;
    }
    return WAVE_MAPPER;
}

} // namespace

std::vector<std::string> LiveCaptioner::list_mic_devices() {
    std::vector<std::string> devices;
    UINT n = waveInGetNumDevs();
    for (UINT i = 0; i < n; ++i) {
        WAVEINCAPSW caps{};
        if (waveInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            std::string name = wide_cstr_to_utf8(caps.szPname);
            if (!name.empty()) devices.push_back(std::move(name));
        }
    }
    return devices;
}

LiveCaptioner::~LiveCaptioner() {
    shutdown();
}

bool LiveCaptioner::ensure_whisper_server_running(const std::function<void(const std::string &)> &log_fn) {
    if (stop_requested_.load()) return false;
    std::lock_guard<std::mutex> lk(srv_mu_);
    if (stop_requested_.load()) return false;
    if (srv_proc_) {
        DWORD code = 0;
        if (GetExitCodeProcess(static_cast<HANDLE>(srv_proc_), &code) && code == STILL_ACTIVE) {
            if (whisper_ping_localhost()) return true;
        }
        CloseHandle(static_cast<HANDLE>(srv_proc_));
        srv_proc_ = nullptr;
    }
    if (whisper_ping_localhost()) return true;

    fs::path wdir = find_whisper_dir();
    if (wdir.empty()) {
        if (log_fn) log_fn("Live Captions: Whisper engine/model not found — re-run RedeemFX-Setup.exe.");
        return false;
    }

    unsigned int hc = std::thread::hardware_concurrency();
    int whisper_threads = (hc >= 12) ? 3 : 2;

    fs::path exe   = wdir / L"whisper-server.exe";
    fs::path model = wdir / L"ggml-base.en-q5_1.bin";
    std::wstring cmd = L"\"" + exe.wstring() + L"\" -m \"" + model.wstring() +
                       L"\" --host 127.0.0.1 --port " + std::to_wstring(WHISPER_PORT) +
                       L" -t " + std::to_wstring(whisper_threads) + L" -l en --no-timestamps --beam-size 1 --best-of 1";

    if (!srv_job_) {
        HANDLE hJob = CreateJobObjectW(nullptr, nullptr);
        if (hJob) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
            jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
            srv_job_ = hJob;
        }
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS,
                        nullptr, wdir.c_str(), &si, &pi)) {
        if (log_fn) log_fn("Live Captions: Failed starting whisper-server.exe.");
        return false;
    }

    if (srv_job_) {
        AssignProcessToJobObject(static_cast<HANDLE>(srv_job_), pi.hProcess);
    }
    CloseHandle(pi.hThread);
    srv_proc_ = pi.hProcess;

    if (log_fn) log_fn("Live Captions: Starting local OpenAI Whisper (base.en)...");

    auto kill_locked = [&]() {
        if (srv_proc_) {
            TerminateProcess(static_cast<HANDLE>(srv_proc_), 0);
            WaitForSingleObject(static_cast<HANDLE>(srv_proc_), 1000);
            CloseHandle(static_cast<HANDLE>(srv_proc_));
            srv_proc_ = nullptr;
        }
    };

    // Wait up to 4 seconds for whisper-server.exe to load ggml-base.en (~500ms typical)
    for (int i = 0; i < 40 && !stop_requested_.load(); ++i) {
        if (whisper_ping_localhost()) {
            if (stop_requested_.load()) {
                kill_locked();
                return false;
            }
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (stop_requested_.load()) {
        kill_locked();
        return false;
    }
    return whisper_ping_localhost();
}

void LiveCaptioner::stop_whisper_server() {
    std::lock_guard<std::mutex> lk(srv_mu_);
    if (srv_proc_) {
        TerminateProcess(static_cast<HANDLE>(srv_proc_), 0);
        WaitForSingleObject(static_cast<HANDLE>(srv_proc_), 1000);
        CloseHandle(static_cast<HANDLE>(srv_proc_));
        srv_proc_ = nullptr;
    }
    if (srv_job_) {
        CloseHandle(static_cast<HANDLE>(srv_job_));
        srv_job_ = nullptr;
    }
}

void LiveCaptioner::start(
    const std::string &mic_device_name,
    std::function<void(const std::string &text, bool is_final)> on_caption,
    std::function<void(const std::string &)> on_log
) {
    if (running_.load() && !stop_requested_.load() && worker_.joinable()) {
        bool same_mic = false;
        {
            std::lock_guard<std::mutex> lk(cb_mu_);
            same_mic = (mic_device_name_ == mic_device_name);
            if (same_mic) {
                on_caption_ = std::move(on_caption);
                on_log_     = std::move(on_log);
            }
        }
        if (same_mic) {
            return;
        }
    }
    stop();
    {
        std::lock_guard<std::mutex> lk(cb_mu_);
        mic_device_name_ = mic_device_name;
        on_caption_      = std::move(on_caption);
        on_log_          = std::move(on_log);
    }
    stop_requested_.store(false);
    running_.store(true);
    worker_ = std::thread(&LiveCaptioner::worker_loop, this);
}

void LiveCaptioner::stop() {
    stop_requested_.store(true);
    stop_whisper_server();
    if (worker_.joinable()) {
        worker_.join();
    }
    stop_whisper_server();
    running_.store(false);
}

void LiveCaptioner::shutdown() {
    stop();
    stop_whisper_server();
}

void LiveCaptioner::worker_loop() {
    std::string wanted_mic;
    std::function<void(const std::string &)> log_fn;
    {
        std::lock_guard<std::mutex> lk(cb_mu_);
        wanted_mic = mic_device_name_;
        log_fn     = on_log_;
    }

    auto emit_caption = [&](const std::string &txt, bool is_final) {
        std::function<void(const std::string &, bool)> cb;
        {
            std::lock_guard<std::mutex> lk(cb_mu_);
            cb = on_caption_;
        }
        if (cb) cb(txt, is_final);
    };

    if (!ensure_whisper_server_running(log_fn)) {
        running_.store(false);
        return;
    }

    std::string active_mic_label;
    UINT dev_id = resolve_wavein_device_id(wanted_mic, active_mic_label);

    WAVEFORMATEX wfx{};
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 1;
    wfx.nSamplesPerSec  = SAMPLE_RATE;
    wfx.wBitsPerSample  = 16;
    wfx.nBlockAlign     = 2;
    wfx.nAvgBytesPerSec = SAMPLE_RATE * 2;

    HANDLE hWaveEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HWAVEIN hWaveIn   = nullptr;

    MMRESULT mm = waveInOpen(&hWaveIn, dev_id, &wfx, reinterpret_cast<DWORD_PTR>(hWaveEvent), 0, CALLBACK_EVENT);
    if (mm != MMSYSERR_NOERROR && dev_id != WAVE_MAPPER) {
        active_mic_label = "Default Windows Mic";
        mm = waveInOpen(&hWaveIn, WAVE_MAPPER, &wfx, reinterpret_cast<DWORD_PTR>(hWaveEvent), 0, CALLBACK_EVENT);
    }
    if (mm != MMSYSERR_NOERROR || !hWaveIn) {
        if (log_fn) log_fn("Live Captions: Could not open microphone '" + active_mic_label + "'.");
        if (hWaveEvent) CloseHandle(hWaveEvent);
        running_.store(false);
        return;
    }

    std::vector<std::vector<int16_t>> bufs(NUM_WAVE_BUFS, std::vector<int16_t>(CHUNK_SAMPLES));
    std::vector<WAVEHDR> hdrs(NUM_WAVE_BUFS);
    for (int i = 0; i < NUM_WAVE_BUFS; ++i) {
        std::memset(&hdrs[i], 0, sizeof(WAVEHDR));
        hdrs[i].lpData         = reinterpret_cast<LPSTR>(bufs[i].data());
        hdrs[i].dwBufferLength = static_cast<DWORD>(CHUNK_SAMPLES * sizeof(int16_t));
        waveInPrepareHeader(hWaveIn, &hdrs[i], sizeof(WAVEHDR));
        waveInAddBuffer(hWaveIn, &hdrs[i], sizeof(WAVEHDR));
    }
    waveInStart(hWaveIn);

    if (log_fn) log_fn("Live Captions (Whisper base.en): Listening on '" + active_mic_label + "'...");

    std::vector<int16_t> preroll;       // Up to 300ms pre-roll before voice trigger
    std::vector<int16_t> utterance_pcm; // Active speech buffer
    bool in_speech = false;
    int silent_chunks = 0;
    int chunks_since_infer = 0;
    std::string last_emitted;
    auto last_infer_at = std::chrono::steady_clock::now() - std::chrono::seconds(2);

    while (!stop_requested_.load()) {
        WaitForSingleObject(hWaveEvent, 60);
        if (stop_requested_.load()) break;

        for (int i = 0; i < NUM_WAVE_BUFS && !stop_requested_.load(); ++i) {
            if (!(hdrs[i].dwFlags & WHDR_DONE)) continue;

            size_t n_samp = hdrs[i].dwBytesRecorded / sizeof(int16_t);
            const int16_t *sptr = bufs[i].data();

            // Compute frame RMS & peak for accurate voice activity detection
            double sum_sq = 0.0;
            int16_t peak_i = 0;
            for (size_t k = 0; k < n_samp; ++k) {
                int16_t v = sptr[k];
                int16_t av = (v == -32768) ? 32767 : static_cast<int16_t>(v < 0 ? -v : v);
                if (av > peak_i) peak_i = av;
                double fn = static_cast<double>(v) / 32768.0;
                sum_sq += fn * fn;
            }
            float rms  = (n_samp > 0) ? static_cast<float>(std::sqrt(sum_sq / static_cast<double>(n_samp))) : 0.0f;
            float peak = static_cast<float>(peak_i) / 32768.0f;

            // Voice activity threshold (keeps out room hiss/silence so Whisper never hallucinates)
            bool voice_here = (rms > 0.011f || peak > 0.045f);

            if (voice_here) {
                if (!in_speech) {
                    in_speech = true;
                    utterance_pcm.clear();
                    utterance_pcm.insert(utterance_pcm.end(), preroll.begin(), preroll.end());
                    chunks_since_infer = 0;
                }
                silent_chunks = 0;
                utterance_pcm.insert(utterance_pcm.end(), sptr, sptr + n_samp);
                ++chunks_since_infer;
            } else {
                // Keep 300ms pre-roll ring so the start of words is never cut off
                preroll.insert(preroll.end(), sptr, sptr + n_samp);
                const size_t max_pre = CHUNK_SAMPLES * 3;
                if (preroll.size() > max_pre) {
                    preroll.erase(preroll.begin(), preroll.begin() + static_cast<ptrdiff_t>(preroll.size() - max_pre));
                }

                if (in_speech) {
                    utterance_pcm.insert(utterance_pcm.end(), sptr, sptr + n_samp);
                    ++silent_chunks;
                    ++chunks_since_infer;
                }
            }

            // Re-queue buffer immediately so mic capture never drops a single sample during inference!
            hdrs[i].dwFlags &= ~WHDR_DONE;
            waveInAddBuffer(hWaveIn, &hdrs[i], sizeof(WAVEHDR));

            if (!in_speech) continue;

            // Keep sliding window capped at ~3.5s to bound per-inference Whisper CPU load
            const size_t max_utt = (SAMPLE_RATE * 35) / 10;
            if (utterance_pcm.size() > max_utt) {
                utterance_pcm.erase(utterance_pcm.begin(), utterance_pcm.begin() + static_cast<ptrdiff_t>(utterance_pcm.size() - max_utt));
            }

            const auto now = std::chrono::steady_clock::now();
            const auto since_last_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_infer_at).count();

            bool end_of_phrase = (silent_chunks >= 7); // 700ms trailing silence -> finalize phrase
            bool interim_due   = (chunks_since_infer >= 13 && utterance_pcm.size() >= 7200 && since_last_ms >= 950); // ~1.3s + 950ms cooldown

            if (end_of_phrase || interim_due) {
                chunks_since_infer = 0;
                std::vector<int16_t> snap = utterance_pcm;
                if (end_of_phrase) {
                    in_speech = false;
                    silent_chunks = 0;
                    utterance_pcm.clear();
                }

                std::string text;
                bool ok = !stop_requested_.load() && whisper_transcribe_pcm(snap, text);
                last_infer_at = std::chrono::steady_clock::now();
                if (ok && !text.empty()) {
                    if (text != last_emitted || end_of_phrase) {
                        last_emitted = text;
                        emit_caption(text, end_of_phrase);
                    }
                }
            }
        }
    }

    waveInStop(hWaveIn);
    waveInReset(hWaveIn);
    for (int i = 0; i < NUM_WAVE_BUFS; ++i) {
        waveInUnprepareHeader(hWaveIn, &hdrs[i], sizeof(WAVEHDR));
    }
    waveInClose(hWaveIn);
    if (hWaveEvent) CloseHandle(hWaveEvent);
    running_.store(false);
}

} // namespace trfx
