#include "mic_capture.hpp"

#include <iostream>
#include <fstream>
#include <cstring>
#include <cmath>
#include <stdexcept>

// ─────────────────────────────────────────────────────────────────────────────
MicCapture::MicCapture(const std::string& device, int sample_rate,
                         int channels, int segment_ms, float silence_threshold)
    : device_(device)
    , sample_rate_(sample_rate)
    , channels_(channels)
    , segment_ms_(segment_ms)
    , silence_threshold_(silence_threshold)
{}

MicCapture::~MicCapture() { stop(); }

// ─────────────────────────────────────────────────────────────────────────────
//  Ouverture ALSA
// ─────────────────────────────────────────────────────────────────────────────
static snd_pcm_t* openAlsa(const std::string& device, int sample_rate,
                              int channels, int& period_frames) {
    snd_pcm_t* handle = nullptr;

    if (snd_pcm_open(&handle, device.c_str(), SND_PCM_STREAM_CAPTURE, 0) < 0)
        throw std::runtime_error("Impossible d'ouvrir le micro ALSA : " + device);

    snd_pcm_hw_params_t* params;
    snd_pcm_hw_params_alloca(&params);
    snd_pcm_hw_params_any(handle, params);

    snd_pcm_hw_params_set_access(handle, params, SND_PCM_ACCESS_RW_INTERLEAVED);
    snd_pcm_hw_params_set_format(handle, params, SND_PCM_FORMAT_S16_LE);

    unsigned int rate = (unsigned int)sample_rate;
    snd_pcm_hw_params_set_rate_near(handle, params, &rate, 0);
    snd_pcm_hw_params_set_channels(handle, params, (unsigned int)channels);

    // Période de 20 ms → traitement en temps réel fluide
    snd_pcm_uframes_t period = (snd_pcm_uframes_t)(sample_rate * 20 / 1000);
    snd_pcm_hw_params_set_period_size_near(handle, params, &period, 0);
    period_frames = (int)period;

    if (snd_pcm_hw_params(handle, params) < 0) {
        snd_pcm_close(handle);
        throw std::runtime_error("Erreur configuration ALSA HW params");
    }

    snd_pcm_prepare(handle);
    return handle;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Boucle de capture (thread séparé)
// ─────────────────────────────────────────────────────────────────────────────
void MicCapture::captureLoop(AudioCallback cb) {
    int period_frames = 0;
    try {
        pcm_handle_ = openAlsa(device_, sample_rate_, channels_, period_frames);
    } catch (const std::exception& e) {
        std::cerr << "[MicCapture] " << e.what() << "\n";
        running_ = false;
        return;
    }

    const int segment_samples = sample_rate_ * segment_ms_ / 1000;
    std::vector<int16_t> period_buf(period_frames * channels_);
    std::vector<int16_t> accumulator;
    accumulator.reserve(segment_samples * 2);

    std::cout << "[MicCapture] Capture démarrée (" << device_ << ", "
              << sample_rate_ << " Hz, segment=" << segment_ms_ << "ms)\n";

    while (running_) {
        int rc = (int)snd_pcm_readi(pcm_handle_, period_buf.data(), period_frames);
        if (rc == -EPIPE) {
            // Overrun — récupérer
            snd_pcm_prepare(pcm_handle_);
            continue;
        } else if (rc < 0) {
            std::cerr << "[MicCapture] Erreur lecture : " << snd_strerror(rc) << "\n";
            break;
        }

        // Si stéréo → downmix mono
        if (channels_ == 2) {
            for (int i = 0; i < rc; ++i)
                accumulator.push_back((int16_t)((period_buf[i * 2] + period_buf[i * 2 + 1]) / 2));
        } else {
            accumulator.insert(accumulator.end(), period_buf.begin(),
                                period_buf.begin() + rc);
        }

        // Quand on a un segment complet → callback
        while ((int)accumulator.size() >= segment_samples) {
            std::vector<int16_t> segment(accumulator.begin(),
                                          accumulator.begin() + segment_samples);
            accumulator.erase(accumulator.begin(),
                              accumulator.begin() + segment_samples);

            float rms = computeRMS(segment);
            if (rms > silence_threshold_) {
                // Appel dans le thread de capture (léger)
                cb(segment, segment_ms_);
            } else {
                // Silence détecté — on peut afficher un indicateur
                std::cout << "\r[Micro] Silence... (RMS=" << rms << ")   " << std::flush;
            }
        }
    }

    snd_pcm_close(pcm_handle_);
    pcm_handle_ = nullptr;
    std::cout << "\n[MicCapture] Capture arrêtée.\n";
}

// ─────────────────────────────────────────────────────────────────────────────
bool MicCapture::start(AudioCallback cb) {
    if (running_) return false;
    running_ = true;
    capture_thread_ = std::thread(&MicCapture::captureLoop, this, cb);
    return true;
}

void MicCapture::stop() {
    running_ = false;
    if (capture_thread_.joinable()) capture_thread_.join();
}

// ─────────────────────────────────────────────────────────────────────────────
//  RMS (niveau sonore)
// ─────────────────────────────────────────────────────────────────────────────
float MicCapture::computeRMS(const std::vector<int16_t>& buf) const {
    if (buf.empty()) return 0.0f;
    double sum = 0.0;
    for (auto s : buf) sum += (double)s * s;
    return (float)std::sqrt(sum / buf.size()) / 32768.0f;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Capture bloquante (pour enrollment)
// ─────────────────────────────────────────────────────────────────────────────
std::vector<int16_t> MicCapture::captureSeconds(float seconds) {
    int period_frames = 0;
    auto* handle = openAlsa(device_, sample_rate_, channels_, period_frames);

    int total_samples = (int)(sample_rate_ * seconds);
    std::vector<int16_t> result;
    result.reserve(total_samples);

    std::vector<int16_t> buf(period_frames * channels_);
    while ((int)result.size() < total_samples) {
        int rc = (int)snd_pcm_readi(handle, buf.data(), period_frames);
        if (rc > 0) {
            if (channels_ == 2) {
                for (int i = 0; i < rc; ++i)
                    result.push_back((int16_t)((buf[i * 2] + buf[i * 2 + 1]) / 2));
            } else {
                result.insert(result.end(), buf.begin(), buf.begin() + rc);
            }
        }
    }

    snd_pcm_close(handle);
    result.resize(total_samples);
    return result;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Sauvegarde WAV
// ─────────────────────────────────────────────────────────────────────────────
bool MicCapture::saveWav(const std::string& path,
                           const std::vector<int16_t>& pcm, int sample_rate) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;

    uint32_t data_size    = (uint32_t)(pcm.size() * 2);
    uint32_t chunk_size   = 36 + data_size;
    uint16_t channels     = 1;
    uint16_t bits         = 16;
    uint32_t byte_rate    = (uint32_t)sample_rate * channels * bits / 8;
    uint16_t block_align  = (uint16_t)(channels * bits / 8);
    uint16_t audio_fmt    = 1; // PCM

    // RIFF header
    f.write("RIFF", 4);
    f.write((char*)&chunk_size, 4);
    f.write("WAVE", 4);
    // fmt chunk
    f.write("fmt ", 4);
    uint32_t fmt_size = 16;
    f.write((char*)&fmt_size, 4);
    f.write((char*)&audio_fmt, 2);
    f.write((char*)&channels, 2);
    f.write((char*)&sample_rate, 4);
    f.write((char*)&byte_rate, 4);
    f.write((char*)&block_align, 2);
    f.write((char*)&bits, 2);
    // data chunk
    f.write("data", 4);
    f.write((char*)&data_size, 4);
    f.write((char*)pcm.data(), data_size);

    return true;
}
