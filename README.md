# Speaker Verification – Temps Réel (C++)

Système de vérification de locuteur en C++ utilisant CAM++ (ONNX) + ALSA.

---

## Prérequis

```bash
# Dépendances système
sudo apt install cmake gcc g++ libasound2-dev git

# Le modèle est déjà téléchargé :
# ~/speackerVerification/campplus-3dspeaker-200k-onnx/CAM++.onnx
# → Input  : "input"  shape [1, frames, 80]
# → Output : 192-dim embedding
```

---

## Compilation

```bash
cd speaker_project/
mkdir build && cd build
cmake ..
make -j4
```

Le binaire `speaker_verification` est créé dans `build/`.

---

## Utilisation

```bash
cd build/

# Assets nécessaires
cp ../assets/fbank_config.json .
cp ~/speackerVerification/campplus-3dspeaker-200k-onnx/CAM++.onnx .

# Lancer
./speaker_verification \
    --onnx CAM++.onnx \
    --fbank fbank_config.json \
    --profiles profiles.json \
    --threshold 0.75 \
    --segment 2000
```

### Arguments

| Argument      | Défaut            | Description                              |
|---------------|-------------------|------------------------------------------|
| `--onnx`      | `campplus.onnx`   | Chemin vers le modèle ONNX               |
| `--fbank`     | `fbank_config.json` | Config extraction features             |
| `--profiles`  | `profiles.json`   | Fichier de sauvegarde des profils        |
| `--device`    | `default`         | Périphérique ALSA (`hw:0,0`, `plughw:1`) |
| `--threshold` | `0.75`            | Seuil similarité cosinus (0.0–1.0)       |
| `--segment`   | `2000`            | Durée d'analyse en ms (1000–3000)        |

---

## Workflow

### 1. Enregistrer un locuteur (menu [1])

Le système te demande :
- **Nom** du locuteur
- **Commandes** à exécuter quand ce locuteur est détecté (ex: `echo "Bonjour Alice"`, `systemctl start monservice`)
- **3 enregistrements** de 3 secondes chacun (parle naturellement)

Les profils sont sauvegardés dans `profiles.json`.

### 2. Vérification temps réel (menu [2])

Le micro capture en continu par fenêtres de `segment_ms`.  
Pour chaque fenêtre :
1. Extraction features FBank 80-dim
2. Inférence CAM++ → embedding 512-dim
3. Similarité cosinus vs tous les profils
4. Si score ≥ seuil → identifié → commandes exécutées

### 3. Test sur fichier WAV (menu [3])

Pour valider un enregistrement existant.

---

## Architecture du code

```
src/
├── main.cpp              ← Menu interactif + orchestration
├── speaker_verifier.cpp  ← FBank + ONNX + cosine similarity
└── mic_capture.cpp       ← Capture ALSA temps réel

include/
├── speaker_verifier.hpp
└── mic_capture.hpp

assets/
└── fbank_config.json     ← Config features compatible CAM++
```

---

## Vérifier les noms I/O du modèle ONNX

**À faire avant de compiler** — les noms `input`/`output` peuvent varier selon l'export :

```bash
# Dans ton env Python (conda activate 3D-Speaker)
cd ~/speackerVerification/campplus-3dspeaker-200k-onnx/
python ~/speaker_project/inspect_onnx.py CAM++.onnx
```

Exemple de sortie attendue :
```
=== INPUTS ===
  name  : 'input'
  shape : [1, 'frame_num', 80]
  type  : tensor(float)

=== OUTPUTS ===
  name  : 'output'           ← ou 'embedding', selon l'export
  shape : [1, 192]
  type  : tensor(float)
```

Si les noms diffèrent, modifie dans `src/speaker_verifier.cpp` :
```cpp
const char* input_names[]  = {"TON_NOM_INPUT"};
const char* output_names[] = {"TON_NOM_OUTPUT"};
```

## Ajuster le seuil

| Seuil  | Comportement                              |
|--------|-------------------------------------------|
| `0.90` | Très strict — peu de faux positifs        |
| `0.75` | **Recommandé** — bon équilibre            |
| `0.60` | Permissif — plus de faux positifs         |

Pour trouver ton seuil optimal : utilise le menu [3] avec des WAVs connus et inconnus.

---

## Trouver ton périphérique micro ALSA

```bash
arecord -l          # liste les cartes
# Utilise "hw:CARD,DEV" ou "plughw:CARD,DEV"
# Ex: --device plughw:1,0
```

---

## Remplacer la DFT par FFTW (performance)

Pour de meilleures performances sur segment long, installer FFTW3 et modifier `computeFBank()` :

```bash
sudo apt install libfftw3-dev
```

Puis dans `CMakeLists.txt` ajouter :
```cmake
find_package(FFTW3 REQUIRED)
target_link_libraries(speaker_verification PRIVATE fftw3f)
```
