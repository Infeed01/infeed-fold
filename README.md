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

## Layer Lock (pagina LAYER LOCK)

Allinea un layer del kick (mid punch, high punch) al layer del sub, così le basse si sommano invece di cancellarsi.

1. Metti FORGE KICK sul gruppo del layer (es. il gruppo MID) e accendi **On** nella pagina Layer Lock.
2. In Ableton apri la sezione **Sidechain** del device e scegli come *Audio From* il gruppo LOW / SUB.
3. Fai suonare il loop e premi **LEARN**: in circa 3 secondi trova polarità, rotazione e ritardo.

| Controllo | Cosa fa |
|---|---|
| On | Accende il Layer Lock (aggiunge circa 31 ms di latenza, compensata dall'host) |
| Invert | Polarità del layer (180°) |
| Rotate | Rotazione di fase delle basse del layer (circa 40–350 Hz), da -90° a +90°. Transiente e parte alta restano uguali |
| Delay | Sposta il layer nel tempo, da -5 a +5 ms (negativo = prima) |
| Learn delay | Se spento, LEARN usa solo polarità e rotazione (il transiente non si sposta) |
| NOW / BEST / LOST | Low end di sub + layer rispetto al sub da solo: adesso, allineato al meglio, e quanto stai perdendo |

Le impostazioni del Layer Lock non cambiano quando carichi un preset: dipendono dal progetto, non dal suono.

## Compilazione

GitHub Actions compila a ogni push su `main` e mette gli zip nel ramo `bin`.

In locale (serve Xcode):

```
cmake -B build -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build build --config Release
```

Basato su JUCE (licenza AGPLv3 per uso non commerciale/open source).
