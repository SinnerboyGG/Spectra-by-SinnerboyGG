# Spectra — by SinnerboyGG

**Italiano** · [English](#english)

[![Release](https://img.shields.io/github/v/release/SinnerboyGG/Spectra-by-SinnerboyGG?include_prereleases)](https://github.com/SinnerboyGG/Spectra-by-SinnerboyGG/releases) [![Licenza: AGPL v3](https://img.shields.io/badge/licenza-AGPLv3-blue.svg)](LICENSE)

Plugin EQ **open source** (VST3 / AU / Standalone) per macOS, Windows e Linux. Download gratuito dalla pagina [Releases](https://github.com/SinnerboyGG/Spectra-by-SinnerboyGG/releases).

EQ di precisione **a zero latenza**, con analisi comparativa tramite **sidechain**: evidenzia in rosso le risonanze e i conflitti in comune tra la traccia e la sorgente in sidechain. Il toggle **Pre/Post** dell'RTA mostra il conflitto che cala mentre tagli con l'EQ.

- 12 bande: Bell, Low/High Shelf, Low/High Cut (da 6 a 96 dB/ott), Notch
- Filtri **analog-matched**: risposta fedele all'analogico fino a Nyquist, senza cramping e senza latenza
- **EQ dinamico** per banda: soglia, range, attack, release; detector **interno** o sul **sidechain** (per banda)
- Elaborazione interna in double (64 bit nativi nelle DAW che li supportano); bande neutre bit-exact
- Comandi: doppio click per creare una banda, trascinamento per frequenza e guadagno (Shift per la regolazione fine), rotella per la Q, click destro per il menu
- **Stereo / Mid / Side per banda** (segmentato **ST | M | S**): ogni banda lavora su L+R, solo sul centro (Mid) o solo sui lati (Side), in Zero Latency e in Linear Phase. Con bande M/S il display mostra due curve: Mid (piena) e Side (tratteggiata)
- Sezione **STEREO**: **Mono Maker** (rende mono tutto cio' che sta sotto la frequenza scelta, 24 dB/ott, a fase lineare in Linear Phase) e **Width** 0-200 %. Lavorano solo sul Side: la somma mono non cambia mai, nessun ritardo o decorrelatore
- Scala dB del display selezionabile, **12 dB** (default, più precisione col mouse) o **24 dB** (selettore "12 | 24" in alto a destra): solo visualizzazione, l'EQ e l'RTA non cambiano

![UI](docs/images/ui.png)

*Sopra: risonanza in comune a 400 Hz evidenziata in rosso. Sotto: taglio con l'EQ in modalità POST, il conflitto sparisce.*

![Pre/Post](docs/images/e2e-pre-post.png)

*Mix al 60 % con un Low Cut ripido: il display mostra la curva reale del mix, compresa la cancellazione di fase vicino al taglio.*

![Mix](docs/images/mix-curve.png)

- **Mix** dry/wet; **Oversampling** Off/2x/4x in Zero Latency (latenza di circa 2 ms dichiarata alla DAW, letta nel footer). Zero Latency senza oversampling resta il default con latenza 0.
- **Linear Phase** opzionale: nessuna rotazione di fase, risposta identica all'analogico fino a Nyquist, EQ dinamico incluso. Quality Low / Medium / High / Max (latenza a 48 kHz: 27 / 48 / 91 / 176 ms, compensata dalla DAW).

All'apertura un **riquadro di benvenuto** spiega in breve le funzioni tipiche di Spectra (italiano o inglese, con le bandierine; lingua iniziale dal sistema). "Non mostrare più" vale per tutte le istanze e i progetti (preferenza utente, non nel progetto); il pulsante **?** accanto alla firma lo riapre quando vuoi.

![Benvenuto](docs/images/welcome.png)

Formati: **VST3** (Windows/macOS/Linux), **AU** (macOS), Standalone.

## Installazione

Scarica lo zip per il tuo sistema dalla pagina [Releases](https://github.com/SinnerboyGG/Spectra-by-SinnerboyGG/releases) ed estrailo. Ogni zip contiene anche `LEGGIMI-README.txt` con le stesse istruzioni.

**macOS** (Apple Silicon e Intel, macOS 11+) — `Spectra-X.Y.Z-macOS.zip`
1. Chiudi la DAW.
2. Copia `Spectra.component` (AU) in `~/Library/Audio/Plug-Ins/Components/` e `Spectra.vst3` in `~/Library/Audio/Plug-Ins/VST3/` (Finder → Vai → Vai alla cartella…).
3. I plugin non sono notarizzati da Apple: se macOS li blocca, nel Terminale:
   ```bash
   xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/Spectra.component
   xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Spectra.vst3
   ```
4. Riapri la DAW e ripeti la scansione dei plugin.

**Windows** (64 bit) — `Spectra-X.Y.Z-Windows.zip`
1. Chiudi la DAW.
2. Copia l'intera cartella `Spectra.vst3` in `C:\Program Files\Common Files\VST3\`.
3. Riapri la DAW e ripeti la scansione. Il plugin non è firmato: se SmartScreen avvisa, "Ulteriori informazioni" → "Esegui comunque".

**Linux** — `Spectra-X.Y.Z-Linux.zip`: copia `Spectra.vst3` in `~/.vst3/`.

## Build

Requisiti: CMake ≥ 3.22, un compilatore C++20 (MSVC 2022, Xcode 15+, GCC 11+/Clang 14+). JUCE viene scaricato in automatico (versione fissata in `CMakeLists.txt`).

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release      # test DSP
```

Gli artefatti si trovano in `build/Spectra_artefacts/Release/{VST3,AU,Standalone}`.
Per installarli direttamente nelle cartelle di sistema: `-DSPECTRA_COPY_AFTER_BUILD=ON`.
Test visivo end-to-end (opzionale): `-DSPECTRA_BUILD_DEVTOOLS=ON`, poi esegui `spectra_render_check`.

Se hai già JUCE in locale e non vuoi scaricarlo: `-DFETCHCONTENT_SOURCE_DIR_JUCE=/percorso/JUCE`.

## Uso rapido del sidechain

| DAW | Come instradare il sidechain |
|---|---|
| Ableton Live | Nel dispositivo: freccia ▸ "Sidechain" → scegli la traccia |
| Logic Pro (AU) | Header del plugin → menu "Side Chain" |
| Cubase / Nuendo | Attiva il pulsante sidechain del plugin, poi invia alla traccia "Side-Chain" |
| Studio One | Pulsante "Side-Chain" nell'header del plugin → invia |
| Reaper | Pulsante "2 in 2 out" (pin connector) → ingressi 3/4 dalla traccia di destinazione/ricezione |
| FL Studio | Routing del mixer → "Sidechain to this track", poi seleziona l'ingresso nel wrapper |
| Bitwig | Selettore sidechain nell'header del dispositivo |

La UI mostra lo stato del sidechain in basso a sinistra (non connesso / silenzio / attivo / uguale al main).

### Sidechain sull'EQ dinamico (per banda)

Il sidechain serve all'analisi dei conflitti e, **opzionalmente per ogni banda**, alla detection dell'EQ dinamico. Nel pannello DINAMICA il segmentato **INT | SC** sceglie la sorgente del detector della banda selezionata:

- **INT** (default): il segnale del canale, filtrato sulla banda. I progetti esistenti non cambiano.
- **SC**: il segnale del bus sidechain, filtrato sulla stessa banda. Esempio: il basso si abbassa solo tra 50 e 90 Hz quando suona la cassa; la voce scava 2-4 kHz nel synth.

Il sidechain **non finisce mai nell'uscita**: muove solo il guadagno della banda. Funziona in Zero Latency (con oversampling il sidechain viene sovracampionato con un oversampler identico, quindi resta allineato) e in Linear Phase (stesso lookahead del detector interno). Il cambio INT/SC è automatizzabile e senza click. Accanto a Threshold un meter mostra il livello del detector rispetto alla soglia: il livello del sidechain di solito è diverso da quello del canale, quindi la soglia va ritarata. Sul display le bande in SC hanno il badge **SC** e il readout mostra `DYN SC -4.2`.

![Sidechain dinamico](docs/images/sidechain-dyn.png)

*Cassa sul sidechain, basso sul main: la banda 2 (70 Hz) scava solo sul colpo di cassa.*

### Stereo / Mid / Side e sezione STEREO

- **ST | M | S** nel pannello banda (o click destro sul nodo → Canale). Una banda **Mid** agisce su ciò che è uguale nei due canali (voce, cassa, basso), una banda **Side** su ciò che è diverso (riverberi, ampiezza stereo). Sul nodo compare la lettera M o S.
- Il detector interno di una banda dinamica Mid o Side ascolta il Mid o il Side; in modalità SC ascolta il sidechain come sempre (es. la cassa abbassa il Mid del basso).
- **MONO**: sotto la frequenza scelta il Side viene filtrato (passa-alto 24 dB/ott), quindi i bassi diventano mono; nel display una linea con l'etichetta MONO. Al minimo è Off.
- **WIDTH**: 0 % = mono, 100 % = invariato, 200 % = Side raddoppiato. Il Mid resta costante, quindi allargando sale solo il Side.
- Su una traccia mono le bande Side, MONO e WIDTH non hanno effetto (in grigio).

![Mid/Side](docs/images/mid-side.png)

*Banda 2 sul Mid (bassi), banda 5 sul Side (aria), Mono Maker a 150 Hz e Width 140 %: curva del Mid e curva del Side tratteggiata.*

Insidie tra DAW:
- Senza routing del sidechain la modalità SC non fa nulla (la banda resta statica): il pannello lo segnala con "sidechain non connesso".
- **Ableton Live:** se il sidechain del device è spento, il bus arriva silenzioso ("sidechain in silenzio").
- **Logic Pro:** senza sorgente selezionata alcune versioni passano il main come sidechain. La UI mostra "= main" e in quel caso SC si comporta come INT.
- **Cubase / Nuendo:** il sidechain va attivato nell'header del plugin, altrimenti il bus non arriva.

## Versioning

SemVer, con un'unica fonte di verità: il file [`VERSION`](VERSION).

## Crediti

- Ideazione, sviluppo e sound design: **SinnerboyGG** — Instagram: [@sinnerboy_gigi](https://www.instagram.com/sinnerboy_gigi/)
- Framework: [JUCE](https://juce.com) (AGPLv3) · VST3 SDK di Steinberg (MIT). VST è un marchio registrato di Steinberg Media Technologies GmbH.

## Licenza

Spectra by SinnerboyGG è software libero, distribuito secondo la **GNU Affero General Public License v3** ([LICENSE](LICENSE)) con i termini aggiuntivi della sezione 7 indicati in [NOTICE](NOTICE):

- **(b)** chi distribuisce Spectra o una sua versione modificata deve mantenere l'attribuzione **"Basato su Spectra by SinnerboyGG"** con il link a questo repository;
- **(c)** le versioni modificate devono essere marcate chiaramente come diverse dall'originale;
- **(e)** il nome e il marchio "Spectra by SinnerboyGG" non possono essere usati per versioni modificate.

Il programma è fornito senza alcuna garanzia.

## Contribuire

Segnalazioni e pull request sono benvenute. Regole del progetto: zero latenza sul percorso audio, nessuna allocazione o lock sul thread audio, ID dei parametri mai modificati. Esegui i test DSP prima di inviare una PR.

Inviando un contributo accetti che sia distribuito con la stessa licenza (AGPLv3 + NOTICE). Se usi il codice di Spectra in un altro progetto o pubblichi un fork, devi mantenere in modo visibile l'attribuzione **"Basato su Spectra by SinnerboyGG"** con il link a https://github.com/SinnerboyGG/Spectra-by-SinnerboyGG, dare un nome diverso alla tua versione e rendere disponibile il codice sorgente (anche a chi la usa in rete).

---

<a id="english"></a>
# Spectra — by SinnerboyGG (English)

[Italiano](#spectra--by-sinnerboygg) · **English**

**Open source** precision EQ plugin (VST3 / AU / Standalone) for macOS, Windows and Linux, with **zero latency** in its default mode and **sidechain conflict analysis**: resonances and frequency clashes shared by your track and the sidechain source are highlighted in red, and the Pre/Post RTA toggle shows the conflict shrinking as you cut.

- 12 bands: Bell, Low/High Shelf, Low/High Cut (6 to 96 dB/oct), Notch, with **analog-matched** filters (no cramping near Nyquist)
- Per-band **dynamic EQ** with internal or **sidechain** detection
- Per-band **Stereo / Mid / Side**, **Mono Maker** and **Stereo Width**
- Dry/wet **Mix**, optional oversampling and optional **Linear Phase** mode (latency reported to the DAW)
- Welcome screen in Italian or English; the **?** button reopens it

Formats: **VST3** (Windows/macOS/Linux), **AU** (macOS), Standalone.

## Installation

Download the zip for your system from [Releases](https://github.com/SinnerboyGG/Spectra-by-SinnerboyGG/releases) and extract it. Each zip includes `LEGGIMI-README.txt` with these instructions.

**macOS** (Apple Silicon and Intel, macOS 11+) — `Spectra-X.Y.Z-macOS.zip`
1. Quit your DAW.
2. Copy `Spectra.component` (AU) to `~/Library/Audio/Plug-Ins/Components/` and `Spectra.vst3` to `~/Library/Audio/Plug-Ins/VST3/`.
3. The plugins are not notarized: if macOS blocks them, run in Terminal:
   ```bash
   xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/Spectra.component
   xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Spectra.vst3
   ```
4. Reopen your DAW and rescan plugins.

**Windows** (64-bit) — `Spectra-X.Y.Z-Windows.zip`: copy the whole `Spectra.vst3` folder to `C:\Program Files\Common Files\VST3\`, then rescan. The plugin is not code-signed: if SmartScreen warns you, choose "More info" → "Run anyway".

**Linux** — `Spectra-X.Y.Z-Linux.zip`: copy `Spectra.vst3` to `~/.vst3/`.

To build from source, see [Build](#build) above (CMake ≥ 3.22, C++20; JUCE is fetched automatically).

## Credits

- Concept, development and sound design: **SinnerboyGG** — Instagram: [@sinnerboy_gigi](https://www.instagram.com/sinnerboy_gigi/)
- Built with [JUCE](https://juce.com) (AGPLv3) and the Steinberg VST3 SDK (MIT). VST is a registered trademark of Steinberg Media Technologies GmbH.

## License

Spectra by SinnerboyGG is free software released under the **GNU Affero General Public License v3** ([LICENSE](LICENSE)) with the additional section 7 terms in [NOTICE](NOTICE):

- **(b)** anyone distributing Spectra or a modified version must keep the attribution **"Basato su Spectra by SinnerboyGG"** ("Based on Spectra by SinnerboyGG") with a link to this repository;
- **(c)** modified versions must be clearly marked as different from the original;
- **(e)** the name and trademark "Spectra by SinnerboyGG" may not be used for modified versions.

No warranty is provided.

## Contributing

Issues and pull requests are welcome. Project rules: zero latency on the audio path, no allocations or locks on the audio thread, parameter IDs never change. Run the DSP tests before opening a PR.

By contributing you agree that your contribution is distributed under the same license (AGPLv3 + NOTICE). If you reuse Spectra's code or publish a fork, you must visibly keep the attribution **"Basato su Spectra by SinnerboyGG"** with a link to https://github.com/SinnerboyGG/Spectra-by-SinnerboyGG, give your version a different name, and make its source code available (including to users interacting with it over a network).
