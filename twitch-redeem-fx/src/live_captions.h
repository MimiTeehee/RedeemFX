#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace trfx {

// High-accuracy local OpenAI Whisper (whisper.cpp ggml-base.en) live mic captioner.
// Captures 16 kHz mono PCM from any selected Windows recording device (waveIn),
// runs energy VAD + pre-roll buffering, and streams crisp word-by-word captions
// via a managed local whisper-server.exe process (auto-killed on shutdown via Job Object).
class LiveCaptioner {
public:
    LiveCaptioner() = default;
    ~LiveCaptioner();

    // Lists all Windows audio input devices (exact names matched by waveInOpen)
    static std::vector<std::string> list_mic_devices();

    // Begins capturing & transcribing from mic_device_name (empty = Windows default mic)
    void start(
        const std::string &mic_device_name,
        std::function<void(const std::string &text, bool is_final)> on_caption,
        std::function<void(const std::string &)> on_log
    );

    // Stops microphone capture (keeps whisper-server warm for instant next trigger)
    void stop();

    // Stops microphone capture AND terminates whisper-server.exe (call on plugin shutdown)
    void shutdown();

    bool is_running() const { return running_.load(); }

private:
    bool ensure_whisper_server_running(const std::function<void(const std::string &)> &log_fn);
    void stop_whisper_server();
    void worker_loop();

    std::atomic<bool> running_{false};
    std::atomic<bool> stop_requested_{false};
    std::thread worker_;

    std::mutex cb_mu_;
    std::string mic_device_name_;
    std::function<void(const std::string &, bool)> on_caption_;
    std::function<void(const std::string &)> on_log_;

    std::mutex srv_mu_;
    void *srv_proc_{nullptr}; // HANDLE
    void *srv_job_{nullptr};  // HANDLE (JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE)
};

} // namespace trfx
