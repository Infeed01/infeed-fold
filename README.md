# INFEED FOLD

Distorsione a piega (wavefolder) per kick hardtechno. VST3 e AU per macOS (Apple Silicon e Intel).

## Controlli

| Controllo | Cosa fa |
|---|---|
| Shape | Sine Fold, Tri Fold, Laser (doppia piega, la più metallica), Tanh, Hard Clip |
| Drive | Quanto spingi il segnale nella curva (0–48 dB). Con le forme Fold, più drive = più pieghe |
| Bias | Rende la curva asimmetrica: armoniche pari, kick più "sporco" |
| Sub Keep | Sotto questa frequenza il kick resta pulito, si distorce solo sopra (Off = tutto distorto) |
| Tone | Passa-basso dopo la distorsione per togliere fruscio e asprezza (Off = aperto) |
| Mix | Dry/wet, allineato in fase anche con Sub Keep attivo |
| Output | Volume d'uscita |
| Oversampling | 1x–8x: più alto = meno aliasing, più CPU. 4x è un buon default |
| Out Clip | Soft clip finale per non superare 0 dB |

## Compilazione

GitHub Actions compila a ogni push su `main` e mette gli zip nel ramo `bin`.

In locale (serve Xcode):

```
cmake -B build -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build build --config Release
```

Basato su JUCE (licenza AGPLv3 per uso non commerciale/open source).
