#pragma once

#include <vector>
#include <string>
#include <atomic>
#include <thread>
#include <functional>
#include <alsa/asoundlib.h>

// ─── Callback appelé quand un segment audio est prêt ─────────────────────────
// Reçoit : buffer PCM 16-bit 16kHz mono + durée en ms
using AudioCallback = std::function<void(const std::vector<int16_t>&, int duration_ms)>;

// ─────────────────────────────────────────────────────────────────────────────
class MicCapture {
public:
    MicCapture(const std::string& device      = "default",
               int                sample_rate  = 16000,
               int                channels     = 1,
               int                segment_ms   = 2000,   // taille d'un segment de traitement
               float              silence_threshold = 0.01f);  // RMS sous lequel on ignore
    ~MicCapture();

    // Lance la capture en arrière-plan ; appelle cb à chaque segment
    bool start(AudioCallback cb);
    void stop();
    bool isRunning() const { return running_; }

    // Sauvegarde un segment WAV (utile pour l'enrollment)
    static bool saveWav(const std::string& path,
                         const std::vector<int16_t>& pcm,
                         int sample_rate = 16000);

    // Capture bloquante d'une durée fixe (pour l'enrollment interactif)
    std::vector<int16_t> captureSeconds(float seconds);

private:
    void captureLoop(AudioCallback cb);
    float computeRMS(const std::vector<int16_t>& buf) const;

    std::string device_;
    int         sample_rate_;
    int         channels_;
    int         segment_ms_;
    float       silence_threshold_;

    snd_pcm_t*  pcm_handle_ = nullptr;
    std::thread capture_thread_;
    std::atomic<bool> running_{false};
};
