#include "speaker_verifier.hpp"
#include "mic_capture.hpp"

#include <iostream>
#include <string>
#include <vector>
#include <map>
#include <csignal>
#include <atomic>
#include <thread>
#include <chrono>
#include <filesystem>

namespace fs = std::filesystem;

// ─── Signal handler pour Ctrl+C ──────────────────────────────────────────────
static std::atomic<bool> g_running{true};
void sigHandler(int) { g_running = false; }

// ─── Exécution d'une commande système ────────────────────────────────────────
void executeCommand(const std::string& speaker, float score,
                    const std::vector<std::string>& commands) {
    std::cout << "\n╔══════════════════════════════════════╗\n";
    std::cout << "║  Locuteur : " << speaker
              << " (score=" << score << ")\n";

    if (commands.empty()) {
        std::cout << "║  [Aucune commande configurée]\n";
    } else {
        for (const auto& cmd : commands) {
            std::cout << "║  → Exécution : " << cmd << "\n";
            std::system(cmd.c_str());  // remplacer par ta logique métier
        }
    }
    std::cout << "╚══════════════════════════════════════╝\n\n";
}

// ─────────────────────────────────────────────────────────────────────────────
//  MENU ENROLLMENT INTERACTIF
// ─────────────────────────────────────────────────────────────────────────────
void enrollMenu(SpeakerVerifier& verifier, MicCapture& mic,
                const std::string& profiles_path) {

    std::cout << "\n=== MODE ENREGISTREMENT ===\n";
    std::cout << "Nom du locuteur : ";
    std::string name;
    std::getline(std::cin, name);
    if (name.empty()) return;

    // Commandes associées
    std::vector<std::string> commands;
    std::cout << "Commandes à exécuter (une par ligne, vide pour terminer) :\n";
    while (true) {
        std::string cmd;
        std::cout << "  commande> ";
        std::getline(std::cin, cmd);
        if (cmd.empty()) break;
        commands.push_back(cmd);
    }

    // Capture de N samples
    const int NUM_SAMPLES = 3;
    const float DURATION  = 3.0f;  // secondes par sample
    std::vector<std::string> wav_files;

    // Dossier temporaire pour les WAVs d'enrollment
    fs::create_directories("enrollment_wavs");

    for (int i = 0; i < NUM_SAMPLES; ++i) {
        std::cout << "\n[" << (i + 1) << "/" << NUM_SAMPLES << "] "
                  << "Parlez pendant " << DURATION << " secondes... (Entrée pour commencer)\n";
        std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        std::cout << "  🎤 Enregistrement...\n";

        auto pcm = mic.captureSeconds(DURATION);

        std::string wav_path = "enrollment_wavs/" + name + "_" + std::to_string(i) + ".wav";
        MicCapture::saveWav(wav_path, pcm, 16000);
        wav_files.push_back(wav_path);
        std::cout << "  ✓ Sauvegardé : " << wav_path << "\n";
    }

    // Enregistrement du profil
    if (verifier.enrollSpeaker(name, wav_files, commands)) {
        verifier.saveProfiles(profiles_path);
        std::cout << "✓ Profil \"" << name << "\" enregistré avec succès !\n";
    }
}

// ─────────────────────────────────────────────────────────────────────────────
//  MODE VÉRIFICATION TEMPS RÉEL
// ─────────────────────────────────────────────────────────────────────────────
void verificationMode(SpeakerVerifier& verifier, MicCapture& mic) {
    if (verifier.numProfiles() == 0) {
        std::cout << "⚠ Aucun profil enregistré. Faites d'abord l'enrollment.\n";
        return;
    }

    std::cout << "\n=== MODE VÉRIFICATION TEMPS RÉEL ===\n";
    std::cout << "Profils chargés : ";
    for (const auto& n : verifier.getSpeakerNames()) std::cout << "\"" << n << "\" ";
    std::cout << "\nCtrl+C pour arrêter.\n\n";

    // Compteur anti-spam : une commande max toutes les 3 sec par locuteur
    std::map<std::string, std::chrono::steady_clock::time_point> last_trigger;
    const auto COOLDOWN = std::chrono::seconds(3);

    std::atomic<int> pending_segments{0};

    mic.start([&](const std::vector<int16_t>& pcm, int /*duration_ms*/) {
        pending_segments++;
        auto [speaker, score] = verifier.verifyBuffer(pcm);
        pending_segments--;

        if (!speaker.empty()) {
            // Vérifier cooldown
            auto now = std::chrono::steady_clock::now();
            bool can_trigger = true;
            auto it = last_trigger.find(speaker);
            if (it != last_trigger.end() &&
                (now - it->second) < COOLDOWN) {
                can_trigger = false;
            }

            if (can_trigger) {
                last_trigger[speaker] = now;

                // Récupérer les commandes du profil
                std::vector<std::string> cmds;
                // (on passe par verifyBuffer qui ne retourne pas les commandes
                //  → les chercher dans les profils via getSpeakerNames())
                executeCommand(speaker, score, cmds);
            } else {
                std::cout << "\r[Vérifié] " << speaker
                          << " (score=" << score
                          << ") — cooldown actif   " << std::flush;
            }
        } else {
            std::cout << "\r[?] Inconnu (meilleur score=" << score << ")   "
                      << std::flush;
        }
    });

    // Boucle principale — attendre Ctrl+C
    while (g_running) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    mic.stop();
}

// ─────────────────────────────────────────────────────────────────────────────
//  MAIN
// ─────────────────────────────────────────────────────────────────────────────
int main(int argc, char* argv[]) {
    std::signal(SIGINT, sigHandler);

    // ── Chemins par défaut ───────────────────────────────────────────────────
    std::string onnx_path    = "campplus.onnx";
    std::string fbank_config = "fbank_config.json";
    std::string profiles_path = "profiles.json";
    std::string mic_device   = "default";
    float threshold          = 0.75f;
    int   segment_ms         = 2000;   // fenêtre d'analyse : 2 secondes

    // ── Parsing arguments simples ────────────────────────────────────────────
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--onnx"      && i + 1 < argc) onnx_path     = argv[++i];
        if (arg == "--fbank"     && i + 1 < argc) fbank_config  = argv[++i];
        if (arg == "--profiles"  && i + 1 < argc) profiles_path = argv[++i];
        if (arg == "--device"    && i + 1 < argc) mic_device    = argv[++i];
        if (arg == "--threshold" && i + 1 < argc) threshold     = std::stof(argv[++i]);
        if (arg == "--segment"   && i + 1 < argc) segment_ms    = std::stoi(argv[++i]);
    }

    std::cout << "╔════════════════════════════════════╗\n";
    std::cout << "║   Speaker Verification Realtime    ║\n";
    std::cout << "╚════════════════════════════════════╝\n";
    std::cout << "Modèle    : " << onnx_path    << "\n";
    std::cout << "Profils   : " << profiles_path << "\n";
    std::cout << "Seuil     : " << threshold    << "\n";
    std::cout << "Segment   : " << segment_ms   << " ms\n\n";

    // ── Chargement modèle ────────────────────────────────────────────────────
    SpeakerVerifier verifier(threshold);
    if (!verifier.loadModel(onnx_path, fbank_config)) {
        std::cerr << "✗ Impossible de charger le modèle ONNX.\n";
        return 1;
    }

    // ── Chargement profils existants ─────────────────────────────────────────
    if (fs::exists(profiles_path)) {
        verifier.loadProfiles(profiles_path);
    }

    // ── Micro ────────────────────────────────────────────────────────────────
    MicCapture mic(mic_device, 16000, 1, segment_ms, 0.01f);

    // ── Menu principal ───────────────────────────────────────────────────────
    while (g_running) {
        std::cout << "\n--- MENU ---\n";
        std::cout << "  [1] Enregistrer un locuteur\n";
        std::cout << "  [2] Lancer la vérification temps réel\n";
        std::cout << "  [3] Tester sur un fichier WAV\n";
        std::cout << "  [4] Afficher les profils\n";
        std::cout << "  [q] Quitter\n";
        std::cout << "Choix : ";

        std::string choice;
        std::getline(std::cin, choice);

        if (choice == "1") {
            enrollMenu(verifier, mic, profiles_path);

        } else if (choice == "2") {
            verificationMode(verifier, mic);

        } else if (choice == "3") {
            std::cout << "Chemin du fichier WAV : ";
            std::string wav_path;
            std::getline(std::cin, wav_path);
            auto [speaker, score] = verifier.verifyWav(wav_path);
            if (!speaker.empty())
                std::cout << "✓ Locuteur identifié : " << speaker
                          << " (score=" << score << ")\n";
            else
                std::cout << "✗ Inconnu (meilleur score=" << score << ")\n";

        } else if (choice == "4") {
            auto names = verifier.getSpeakerNames();
            if (names.empty()) {
                std::cout << "Aucun profil enregistré.\n";
            } else {
                std::cout << "Profils (" << names.size() << ") :\n";
                for (const auto& n : names) std::cout << "  - " << n << "\n";
            }

        } else if (choice == "q" || choice == "Q") {
            break;
        }

        g_running = true; // reset si Ctrl+C dans vérification
    }

    std::cout << "Au revoir.\n";
    return 0;
}
