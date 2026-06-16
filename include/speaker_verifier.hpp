#pragma once

#include <string>
#include <vector>
#include <map>
#include <memory>
#include <functional>
#include <onnxruntime_cxx_api.h>

// ─── Structure profil locuteur ────────────────────────────────────────────────
struct SpeakerProfile {
    std::string name;
    std::vector<float> embedding;   // vecteur 512-dim (moyenne de N enregistrements)
    std::vector<std::string> commands; // commandes autorisées pour ce locuteur
};

// ─── Config FBank (doit correspondre à assets/fbank_config.json) ──────────────
struct FBankConfig {
    int    num_mel_bins   = 80;
    int    frame_length   = 25;    // ms
    int    frame_shift    = 10;    // ms
    float  sample_rate    = 16000.0f;
    float  low_freq       = 20.0f;
    float  high_freq      = 0.0f;  // 0 = sample_rate/2
    bool   use_energy     = false;
    float  dither         = 0.0f;
};

// ─── Classe principale ────────────────────────────────────────────────────────
class SpeakerVerifier {
public:
    explicit SpeakerVerifier(float threshold = 0.75f);
    ~SpeakerVerifier() = default;

    // Initialisation
    bool loadModel(const std::string& onnx_path,
                   const std::string& fbank_config_path);

    // Enregistrement d'un locuteur (passe plusieurs WAVs pour moyenner)
    bool enrollSpeaker(const std::string& name,
                       const std::vector<std::string>& wav_files,
                       const std::vector<std::string>& commands = {});

    // Sauvegarde / chargement des profils
    bool saveProfiles(const std::string& json_path) const;
    bool loadProfiles(const std::string& json_path);

    // Vérification depuis un buffer PCM 16-bit 16kHz mono
    // Retourne {nom_locuteur, score}  — nom vide si rejeté
    std::pair<std::string, float> verifyBuffer(const std::vector<int16_t>& pcm);

    // Vérification depuis un fichier WAV
    std::pair<std::string, float> verifyWav(const std::string& wav_path);

    // Accesseurs
    void setThreshold(float t) { threshold_ = t; }
    float getThreshold() const { return threshold_; }
    size_t numProfiles() const { return profiles_.size(); }
    std::vector<std::string> getSpeakerNames() const;

private:
    // Extraction embedding depuis PCM float normalisé [-1,1]
    std::vector<float> extractEmbedding(const std::vector<float>& pcm_float,
                                         float sample_rate = 16000.0f);

    // FBank features [frames x num_mel_bins]
    std::vector<std::vector<float>> computeFBank(const std::vector<float>& pcm,
                                                  float sample_rate);

    // Similarité cosinus
    static float cosineSimilarity(const std::vector<float>& a,
                                   const std::vector<float>& b);

    // Moyenne de plusieurs embeddings
    static std::vector<float> meanEmbedding(
        const std::vector<std::vector<float>>& embeddings);

    // Lecture WAV → PCM int16
    std::vector<int16_t> readWav(const std::string& path,
                                  int& out_sample_rate) const;

    float threshold_;
    FBankConfig fbank_cfg_;
    std::vector<SpeakerProfile> profiles_;

    // ONNX Runtime
    Ort::Env env_;
    std::unique_ptr<Ort::Session> session_;
    Ort::AllocatorWithDefaultOptions allocator_;
    bool model_loaded_ = false;
};
