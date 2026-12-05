# Changelog

Formato: [Keep a Changelog](https://keepachangelog.com/it/1.1.0/) — versioni: [SemVer](https://semver.org/lang/it/).

## [Unreleased]

## [0.2.0] - 2026-12-05

### Added
- **Open source con licenza GNU AGPLv3** (`LICENSE`) e termini aggiuntivi della sezione 7 in `NOTICE`: attribuzione "Basato su Spectra by SinnerboyGG", versioni modificate marcate come diverse, nessun diritto sul nome/marchio. Intestazione SPDX nei file sorgente.
- Riga discreta "Open source · AGPLv3 · github.com/SinnerboyGG/Spectra-by-SinnerboyGG" nel riquadro di benvenuto (avvisi legali, sezione 5d).
- Zip di release con `LICENSE.txt`, `NOTICE.txt`, `SOURCE.txt` (link al sorgente esatto della build) e `LEGGIMI-README.txt` con le istruzioni d'installazione; README in italiano e inglese.

### Fixed
- macOS (Apple Silicon): disattivata la contrazione FMA del compilatore (`-ffp-contract=off` con GCC/Clang). Bypass, Mix 0 e bande neutre tornano identici bit per bit al segnale dry.

### Changed
- CI: avvio solo su push di `main`, tag `vX.Y.Z` e manuale; verifica che i binari macOS siano universali (arm64 + x86_64).
- **Riquadro di benvenuto** all'apertura dell'editor: overlay interno nello stile della UI (vetro, logo, colori), non una finestra separata ne' modale (compatibile con tutte le DAW e con pluginval). Spiega in breve cio' che e' peculiare di Spectra: analisi dei conflitti via sidechain, PRE / POST, dinamica dal sidechain. Si chiude con **Inizia** o la X (il click sullo sfondo non lo chiude).
- Testo del riquadro in **italiano e inglese** con selettore a bandierine Italia / USA disegnate con la grafica (non emoji). Lingua iniziale dal sistema operativo, scelta ricordata. Si traduce solo il riquadro.
- Checkbox **"Non mostrare piu'" / "Don't show again"** salvata nelle preferenze utente globali (`SinnerboyGG/Spectra.settings`, chiavi `showWelcome` e `welcomeLang`), non nello stato del plugin: vale per tutte le istanze, DAW e progetti. Il file si legge e scrive solo sul thread UI.
- Pulsante **"?"** nell'header, accanto alla firma, per riaprire il riquadro in qualsiasi momento (senza modificare la preferenza).
- Test: preferenza assente, spunta e riapertura, chiusura senza spunta, nessun accesso al file fuori dal thread UI, lingua di sistema e lingua ricordata; render check con `welcome_it.png` e `welcome_en.png` e verifica del pulsante "?".
- **Stereo / Mid / Side per banda** (parametro `b{i}_ch`: Stereo / Mid / Side, default Stereo, automatizzabile, versionHint 5). In Zero Latency (anche con oversampling) una banda Mid o Side filtra solo `(L+R)/2` o `(L-R)/2` e aggiunge a L e R solo la differenza introdotta dal filtro: ricostruzione esatta, nessun costo per le bande Stereo. In Linear Phase, con almeno una banda Mid/Side, due kernel `K_mid` e `K_side` (sempre 2 convoluzioni, crossfade esistente). Detector interno nel dominio della banda (Mid o Side), sidechain invariato. Ingresso mono: Mid = segnale intero, Side senza effetto. Cambio di canale con la dissolvenza del cambio di tipo, senza click.
- **Mono Maker** (`mono_freq`, 0-500 Hz, sotto 20 Hz = Off, versionHint 6): passa-alto Butterworth 24 dB/ott sul solo Side; in Linear Phase dentro `K_side`, quindi a fase lineare. **Stereo Width** (`stereo_width`, 0-200 %, versionHint 6): scalare sul Side con smoothing di 20 ms. Il Mid non viene mai toccato: somma mono identica, nessun ritardo, Haas, all-pass o decorrelatore. Con Mono Off e Width 100 % lo stadio e' escluso del tutto.
- UI: segmentato **ST | M | S** nel pannello banda, lettera **M**/**S** sul nodo, readout `MID`/`SIDE`, sottomenu **Canale** nel click destro; con bande Mid/Side il display mostra la curva del **Mid** e quella del **Side** (tratteggiata) con legenda. Sezione **STEREO** nell'header con le manopole **MONO** e **WIDTH** (grigie su ingresso mono) e marker **MONO** nel display. Larghezza minima dell'editor 1220 px.
- Test: null test bit-exact rispetto al motore della sessione 3 (copia congelata in `tests/reference/`) in ZL a 48/96/192 kHz, float e double, con dinamica, sidechain e automazione, e in LP; ricostruzione M/S; Mid/Side su segnali Mid e Side (ZL e LP); risposte Mid/Side display == misura e LP == ZL; ingresso mono; detector interno Mid/Side; cambio di canale senza click; Mono Maker (Side 50 Hz < -30 dB, 1 kHz invariato, Mid bit-exact; LP simmetrico e con lo stesso modulo); Width 0/200 %; somma mono invariata entro 1e-12; render check con banda Mid, banda Side, doppia curva e sezione STEREO.
- **Sidechain esterno per banda sull'EQ dinamico** (parametro `b{i}_dyn_src`: Internal / Sidechain, default Internal, automatizzabile). Il detector della banda puo' leggere il bus sidechain filtrato sulla stessa banda, in Zero Latency (con oversampling: sidechain sovracampionato con un oversampler identico, detector allineati) e in Linear Phase (stesso lookahead). Cambio di sorgente senza click (dissolvenza di 5 ms del detector + smoothing del delta), sidechain assente o silenzioso = banda statica, sidechain mai nell'uscita. Nessuna allocazione sul thread audio.
- UI: segmentato **INT | SC** nel pannello DINAMICA con avviso se il sidechain non e' connesso, **meter del detector** rispetto alla soglia, badge **SC** sul nodo, readout `DYN SC`.
- **Scala dB del display** 12 dB / 24 dB (parametro `display_range`, default 12 dB, non automatizzabile): griglia ogni 3 dB a ±12 e ogni 6 dB a ±24, nodi oltre la scala appoggiati al bordo. EQ e RTA invariati.
- Test: sidechain contro interno (ZL e LP), sidechain assente o silenzioso, cambio di sorgente a meta' blocco senza discontinuita', allineamento del transiente (ZL 1x/2x/4x e LP), null test "sidechain mai nell'uscita" in ogni modalita'; render check con cassa sul sidechain e basso sul main.
- Modalita' **Linear Phase** (segmentato ZERO LATENCY / LINEAR PHASE nell'header): un unico FIR a fase lineare dal prototipo analogico ideale, risposta identica all'analogico fino a Nyquist (entro 0,02 dB a 44,1 kHz). Finestra Kaiser sulla coda, kernel simmetrico per costruzione, convoluzione partizionata in double. Quality Low / Medium / High / Max (latenza a 48 kHz: 27 / 48 / 91 / 176 ms), dichiarata alla DAW. Kernel ricalcolati su un thread in background con crossfade di 20 ms; in bounce offline calcolo sincrono.
- **EQ dinamico in Linear Phase**: kernel differenziali per banda, esatti a riposo e a range pieno, con lookahead naturale pari all'attacco.
- Test: FFT, latenza e identita', simmetria del kernel, fedelta' e fase lineare, Mix e null test bit-exact in Linear Phase, crossfade senza click, dinamica, thread di lavoro, cambio di modalita' e qualita' a runtime (offline e tempo reale).
- Manopola **Mix** dry/wet (parametro `mix`, automatizzabile), prima del guadagno d'uscita. Il display mostra la curva reale del mix, interazione di fase inclusa (`|(1-m) + m*H|`).
- **Oversampling** Off / 2x / 4x (parametro `oversampling`, non automatizzabile), solo in Zero Latency: filtri half-band FIR equiripple a fase lineare (polifase, 110 dB), risposta entro 0,2 dB dall'analogico fino a 20 kHz anche a 44,1 kHz. Latenza piccola e dichiarata alla DAW (circa 1-2 ms).
- Infrastruttura della latenza: dry di Mix e bypass e tap dell'analizzatore passano in una linea di ritardo preallocata; la latenza cambia solo al cambio di modalita' (dissolvenza di 5 ms), mai per automazione. Readout della latenza nel footer.
- Parametri `phase_mode` (Zero Latency / Linear Phase) e `lp_quality` (Low/Medium/High/Max), non automatizzabili.
- Test d'integrazione sul processor (`spectra_plugin_tests`, in ctest): null test bit-exact del dry ritardato in ogni modalita' (Mix 0 %, bypass, bypass dell'host, bande neutre, float e double), fedelta' con 2x, allineamento dry/wet, cambio di modalita' a runtime.

### Changed
- Il sidechain serve all'analisi e, opzionalmente per banda, alla detection dinamica (prima: solo analisi). Il default resta Interno: i progetti esistenti non cambiano.
- Scala verticale del display di default a ±12 dB (prima fissa a ±24 dB).
- CI: macOS su `macos-15` (invece di `macos-latest`, spesso senza runner disponibili), sempre build universale arm64 + x86_64 con auval; timeout di 60 minuti per job.
- Zero Latency resta il default con latenza 0. La larghezza minima dell'editor passa a 1060 px per i nuovi controlli dell'header.
- `Equalizer` produce solo il segnale elaborato; Mix, bypass e guadagno d'uscita sono nel nuovo `DryWetMixer` (C++ puro).
- EQ a 12 bande a zero latenza con filtri "analog-matched" (metodo Vicanek) eseguiti su struttura SVF: Bell, Low/High Shelf, Low/High Cut, Notch.
- Pendenze dei cut da 6 a 96 dB/ott.
- EQ dinamico per banda (soglia, range, attack, release), con visualizzazione dell'escursione.
- Elaborazione in double precision.
- UI premium "vetro lucido": logo con prisma, nodi a sfera, aree colorate per banda, readout al passaggio del mouse, menu contestuale.
- Bus sidechain usato solo per l'analisi, con rilevamento dello stato (non connesso / silenzio / attivo / uguale al main).
- RTA con toggle Pre/Post ed evidenziazione rossa dei conflitti/risonanze in comune.
- Bypass morbido collegato al bypass nativo della DAW; latenza dichiarata 0.
- UI ridimensionabile con la firma "by SinnerboyGG" e la versione visibili.
- CI: build Win/macOS/Linux, test DSP, pluginval, auval, release automatica sui tag.
