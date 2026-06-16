#include "speaker_verifier.hpp"

#include <cmath>
#include <numeric>
#include <algorithm>
#include <stdexcept>
#include <fstream>
#include <iostream>
#include <cstring>

// JSON (nlohmann, header-only)
#include <nlohmann/json.hpp>
using json = nlohmann::json;

// ─────────────────────────────────────────────────────────────────────────────
//  Helpers internes
// ─────────────────────────────────────────────────────────────────────────────

static void preemphasis(std::vector<float>& signal, float coeff = 0.97f) {
    for (int i = (int)signal.size() - 1; i > 0; --i)
        signal[i] -= coeff * signal[i - 1];
    signal[0] *= (1.0f - coeff);
}

static std::vector<float> hammingWindow(int size) {
    std::vector<float> w(size);
    for (int i = 0; i < size; ++i)
        w[i] = 0.54f - 0.46f * std::cos(2.0f * M_PI * i / (size - 1));
    return w;
}

// Mel conversion
static float hzToMel(float hz)  { return 2595.0f * std::log10(1.0f + hz / 700.0f); }
static float melToHz(float mel) { return 700.0f * (std::pow(10.0f, mel / 2595.0f) - 1.0f); }

// ─────────────────────────────────────────────────────────────────────────────
//  Constructeur
// ─────────────────────────────────────────────────────────────────────────────

SpeakerVerifier::SpeakerVerifier(float threshold)
    : threshold_(threshold)
    , env_(ORT_LOGGING_LEVEL_WARNING, "SpeakerVerifier")
{}

// ─────────────────────────────────────────────────────────────────────────────
//  Chargement modèle
// ─────────────────────────────────────────────────────────────────────────────

bool SpeakerVerifier::loadModel(const std::string& onnx_path,
                                 const std::string& fbank_config_path) {
    // Lecture config FBank
    try {
        std::ifstream f(fbank_config_path);
        if (f.is_open()) {
            json cfg = json::parse(f);
            if (cfg.contains("num_mel_bins"))  fbank_cfg_.num_mel_bins  = cfg["num_mel_bins"];
            if (cfg.contains("frame_length"))  fbank_cfg_.frame_length  = cfg["frame_length"];
            if (cfg.contains("frame_shift"))   fbank_cfg_.frame_shift   = cfg["frame_shift"];
            if (cfg.contains("sample_rate"))   fbank_cfg_.sample_rate   = cfg["sample_rate"];
            if (cfg.contains("low_freq"))      fbank_cfg_.low_freq      = cfg["low_freq"];
            if (cfg.contains("high_freq"))     fbank_cfg_.high_freq     = cfg["high_freq"];
            if (cfg.contains("dither"))        fbank_cfg_.dither        = cfg["dither"];
        }
    } catch (...) {
        std::cerr << "[SpeakerVerifier] Impossible de lire " << fbank_config_path
                  << " — config par défaut utilisée.\n";
    }

    // Chargement session ONNX
    try {
        Ort::SessionOptions opts;
        opts.SetIntraOpNumThreads(2);
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        session_ = std::make_unique<Ort::Session>(env_, onnx_path.c_str(), opts);
        model_loaded_ = true;
        std::cout << "[SpeakerVerifier] Modèle chargé : " << onnx_path << "\n";
        return true;
    } catch (const Ort::Exception& e) {
        std::cerr << "[SpeakerVerifier] Erreur ONNX : " << e.what() << "\n";
        return false;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
//  FBank features
// ─────────────────────────────────────────────────────────────────────────────

std::vector<std::vector<float>> SpeakerVerifier::computeFBank(
    const std::vector<float>& pcm, float sample_rate) {

    const int frame_len_samples = (int)(fbank_cfg_.frame_length * sample_rate / 1000.0f);
    const int frame_shift_samples = (int)(fbank_cfg_.frame_shift * sample_rate / 1000.0f);
    const int num_bins = fbank_cfg_.num_mel_bins;
    const int fft_size = 512; // prochain puissance de 2 >= frame_len_samples

    std::vector<float> signal(pcm);
    preemphasis(signal);

    auto window = hammingWindow(frame_len_samples);

    // Filtre mel
    float mel_low  = hzToMel(fbank_cfg_.low_freq);
    float mel_high = hzToMel(fbank_cfg_.high_freq > 0 ? fbank_cfg_.high_freq
                                                       : sample_rate / 2.0f);
    std::vector<float> mel_points(num_bins + 2);
    for (int i = 0; i < num_bins + 2; ++i)
        mel_points[i] = melToHz(mel_low + (mel_high - mel_low) * i / (num_bins + 1));

    // Convertir en bins FFT
    std::vector<int> bins(num_bins + 2);
    for (int i = 0; i < num_bins + 2; ++i)
        bins[i] = (int)std::floor((fft_size + 1) * mel_points[i] / sample_rate);

    // Calcul frames
    int num_frames = 1 + (int)(((int)signal.size() - frame_len_samples) / frame_shift_samples);
    if (num_frames <= 0) return {};

    std::vector<std::vector<float>> fbank(num_frames, std::vector<float>(num_bins, 0.0f));

    for (int f = 0; f < num_frames; ++f) {
        int start = f * frame_shift_samples;

        // Fenêtrage
        std::vector<float> frame(fft_size, 0.0f);
        for (int i = 0; i < frame_len_samples && (start + i) < (int)signal.size(); ++i)
            frame[i] = signal[start + i] * window[i];

        // FFT DFT simple (suffisant pour des frames courtes, remplacer par FFTW si besoin)
        std::vector<float> power(fft_size / 2 + 1, 0.0f);
        for (int k = 0; k <= fft_size / 2; ++k) {
            float re = 0.0f, im = 0.0f;
            for (int n = 0; n < fft_size; ++n) {
                float angle = 2.0f * M_PI * k * n / fft_size;
                re += frame[n] * std::cos(angle);
                im -= frame[n] * std::sin(angle);
            }
            power[k] = re * re + im * im;
        }

        // Filtres mel
        for (int m = 0; m < num_bins; ++m) {
            float val = 0.0f;
            for (int k = bins[m]; k < bins[m + 1]; ++k)
                val += power[k] * (float)(k - bins[m]) / (bins[m + 1] - bins[m]);
            for (int k = bins[m + 1]; k < bins[m + 2]; ++k)
                val += power[k] * (float)(bins[m + 2] - k) / (bins[m + 2] - bins[m + 1]);
            fbank[f][m] = std::log(std::max(val, 1e-10f));
        }
    }

    // CMVN : soustraction de la moyenne par bin (frames.mean(axis=0))
    // NB: ce modèle n'applique PAS de normalisation de variance
    for (int m = 0; m < num_bins; ++m) {
        float mean = 0.0f;
        for (int f = 0; f < num_frames; ++f) mean += fbank[f][m];
        mean /= num_frames;
        for (int f = 0; f < num_frames; ++f) fbank[f][m] -= mean;
    }

    return fbank;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Extraction embedding via ONNX
// ─────────────────────────────────────────────────────────────────────────────

std::vector<float> SpeakerVerifier::extractEmbedding(const std::vector<float>& pcm_float,
                                                       float sample_rate) {
    if (!model_loaded_) throw std::runtime_error("Modèle non chargé");

    auto fbank = computeFBank(pcm_float, sample_rate);
    if (fbank.empty()) return {};

    int num_frames = (int)fbank.size();
    int num_bins   = fbank_cfg_.num_mel_bins;

    // Aplatir [1, frames, bins]
    std::vector<float> input_data(num_frames * num_bins);
    for (int f = 0; f < num_frames; ++f)
        for (int b = 0; b < num_bins; ++b)
            input_data[f * num_bins + b] = fbank[f][b];

    std::array<int64_t, 3> input_shape = {1, num_frames, num_bins};

    auto mem_info = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    auto input_tensor = Ort::Value::CreateTensor<float>(
        mem_info, input_data.data(), input_data.size(),
        input_shape.data(), input_shape.size());

    // Noms I/O du modèle CAM++ 200k (CAM++.onnx)
    const char* input_names[]  = {"feats"};
    const char* output_names[] = {"embs"};

    auto outputs = session_->Run(Ort::RunOptions{nullptr},
                                  input_names, &input_tensor, 1,
                                  output_names, 1);

    float* out_data = outputs[0].GetTensorMutableData<float>();
    auto out_shape  = outputs[0].GetTensorTypeAndShapeInfo().GetShape();
    int  emb_dim    = (int)out_shape[1];

    // Normalisation L2
    std::vector<float> emb(out_data, out_data + emb_dim);
    float norm = 0.0f;
    for (auto v : emb) norm += v * v;
    norm = std::sqrt(norm + 1e-8f);
    for (auto& v : emb) v /= norm;

    return emb;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Similarité cosinus
// ─────────────────────────────────────────────────────────────────────────────

float SpeakerVerifier::cosineSimilarity(const std::vector<float>& a,
                                          const std::vector<float>& b) {
    // Les embeddings sont déjà normalisés L2 → cosine = dot product
    float dot = 0.0f;
    for (size_t i = 0; i < a.size(); ++i) dot += a[i] * b[i];
    return dot;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Moyenne embeddings
// ─────────────────────────────────────────────────────────────────────────────

std::vector<float> SpeakerVerifier::meanEmbedding(
    const std::vector<std::vector<float>>& embeddings) {

    if (embeddings.empty()) return {};
    int dim = (int)embeddings[0].size();
    std::vector<float> mean(dim, 0.0f);
    for (const auto& e : embeddings)
        for (int i = 0; i < dim; ++i) mean[i] += e[i];
    float n = (float)embeddings.size();
    for (auto& v : mean) v /= n;

    // Re-normalisation L2
    float norm = 0.0f;
    for (auto v : mean) norm += v * v;
    norm = std::sqrt(norm + 1e-8f);
    for (auto& v : mean) v /= norm;

    return mean;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Lecture WAV (PCM 16-bit, mono, little-endian)
// ─────────────────────────────────────────────────────────────────────────────

std::vector<int16_t> SpeakerVerifier::readWav(const std::string& path,
                                                int& out_sample_rate) const {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("Impossible d'ouvrir : " + path);

    // RIFF header
    char riff[4]; f.read(riff, 4);
    uint32_t chunk_size; f.read((char*)&chunk_size, 4);
    char wave[4]; f.read(wave, 4);

    // fmt chunk
    char fmt[4]; f.read(fmt, 4);
    uint32_t fmt_size; f.read((char*)&fmt_size, 4);
    uint16_t audio_fmt; f.read((char*)&audio_fmt, 2);
    uint16_t channels;  f.read((char*)&channels, 2);
    uint32_t sample_rate; f.read((char*)&sample_rate, 4);
    uint32_t byte_rate; f.read((char*)&byte_rate, 4);
    uint16_t block_align; f.read((char*)&block_align, 2);
    uint16_t bits_per_sample; f.read((char*)&bits_per_sample, 2);

    if (fmt_size > 16) f.seekg(fmt_size - 16, std::ios::cur);

    out_sample_rate = (int)sample_rate;

    // data chunk (chercher "data" si d'autres chunks sont présents)
    char chunk_id[4];
    uint32_t data_size = 0;
    while (f.read(chunk_id, 4)) {
        f.read((char*)&data_size, 4);
        if (std::strncmp(chunk_id, "data", 4) == 0) break;
        f.seekg(data_size, std::ios::cur);
    }

    int num_samples = (int)(data_size / (bits_per_sample / 8));
    std::vector<int16_t> pcm(num_samples);
    f.read((char*)pcm.data(), data_size);

    // Si stéréo → garder canal gauche
    if (channels == 2) {
        std::vector<int16_t> mono(num_samples / 2);
        for (int i = 0; i < (int)mono.size(); ++i) mono[i] = pcm[i * 2];
        return mono;
    }
    return pcm;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Enrollment
// ─────────────────────────────────────────────────────────────────────────────

bool SpeakerVerifier::enrollSpeaker(const std::string& name,
                                     const std::vector<std::string>& wav_files,
                                     const std::vector<std::string>& commands) {
    std::vector<std::vector<float>> embeddings;
    for (const auto& wav : wav_files) {
        try {
            int sr;
            auto pcm_int = readWav(wav, sr);
            // Normaliser int16 → float [-1, 1]
            std::vector<float> pcm_float(pcm_int.size());
            for (size_t i = 0; i < pcm_int.size(); ++i)
                pcm_float[i] = pcm_int[i] / 32768.0f;

            auto emb = extractEmbedding(pcm_float, (float)sr);
            if (!emb.empty()) {
                embeddings.push_back(emb);
                std::cout << "[Enroll] " << name << " ← " << wav << " OK\n";
            }
        } catch (const std::exception& e) {
            std::cerr << "[Enroll] Erreur sur " << wav << " : " << e.what() << "\n";
        }
    }

    if (embeddings.empty()) {
        std::cerr << "[Enroll] Aucun embedding valide pour " << name << "\n";
        return false;
    }

    // Chercher si le locuteur existe déjà
    for (auto& p : profiles_) {
        if (p.name == name) {
            p.embedding = meanEmbedding(embeddings);
            p.commands  = commands;
            std::cout << "[Enroll] Profil " << name << " mis à jour.\n";
            return true;
        }
    }

    profiles_.push_back({name, meanEmbedding(embeddings), commands});
    std::cout << "[Enroll] Profil " << name << " créé (" << embeddings.size()
              << " samples).\n";
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Sauvegarde / chargement profils JSON
// ─────────────────────────────────────────────────────────────────────────────

bool SpeakerVerifier::saveProfiles(const std::string& json_path) const {
    json j = json::array();
    for (const auto& p : profiles_) {
        json entry;
        entry["name"]      = p.name;
        entry["embedding"] = p.embedding;
        entry["commands"]  = p.commands;
        j.push_back(entry);
    }
    std::ofstream f(json_path);
    if (!f) return false;
    f << j.dump(2);
    std::cout << "[SpeakerVerifier] " << profiles_.size()
              << " profils sauvegardés dans " << json_path << "\n";
    return true;
}

bool SpeakerVerifier::loadProfiles(const std::string& json_path) {
    std::ifstream f(json_path);
    if (!f) { std::cerr << "[SpeakerVerifier] Fichier introuvable : " << json_path << "\n"; return false; }
    try {
        json j = json::parse(f);
        profiles_.clear();
        for (const auto& entry : j) {
            SpeakerProfile p;
            p.name      = entry["name"].get<std::string>();
            p.embedding = entry["embedding"].get<std::vector<float>>();
            if (entry.contains("commands"))
                p.commands = entry["commands"].get<std::vector<std::string>>();
            profiles_.push_back(p);
        }
        std::cout << "[SpeakerVerifier] " << profiles_.size() << " profils chargés.\n";
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[SpeakerVerifier] Erreur JSON : " << e.what() << "\n";
        return false;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
//  Vérification depuis buffer PCM
// ─────────────────────────────────────────────────────────────────────────────

std::pair<std::string, float> SpeakerVerifier::verifyBuffer(
    const std::vector<int16_t>& pcm) {

    if (profiles_.empty()) return {"", 0.0f};

    std::vector<float> pcm_float(pcm.size());
    for (size_t i = 0; i < pcm.size(); ++i)
        pcm_float[i] = pcm[i] / 32768.0f;

    std::vector<float> emb;
    try {
        emb = extractEmbedding(pcm_float, fbank_cfg_.sample_rate);
    } catch (const std::exception& e) {
        std::cerr << "[Verify] Erreur extraction : " << e.what() << "\n";
        return {"", 0.0f};
    }
    if (emb.empty()) return {"", 0.0f};

    // Comparer à tous les profils
    std::string best_name;
    float best_score = -1.0f;
    for (const auto& p : profiles_) {
        float score = cosineSimilarity(emb, p.embedding);
        if (score > best_score) {
            best_score = score;
            best_name  = p.name;
        }
    }

    if (best_score >= threshold_)
        return {best_name, best_score};
    return {"", best_score};
}

// ─────────────────────────────────────────────────────────────────────────────
//  Vérification depuis fichier WAV
// ─────────────────────────────────────────────────────────────────────────────

std::pair<std::string, float> SpeakerVerifier::verifyWav(const std::string& wav_path) {
    int sr;
    auto pcm = readWav(wav_path, sr);
    return verifyBuffer(pcm);
}

std::vector<std::string> SpeakerVerifier::getSpeakerNames() const {
    std::vector<std::string> names;
    for (const auto& p : profiles_) names.push_back(p.name);
    return names;
}
