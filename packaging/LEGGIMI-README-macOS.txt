SPECTRA by SinnerboyGG - macOS (Apple Silicon + Intel)
=====================================================

ITALIANO - Installazione
1. Chiudi la DAW.
2. Copia "Spectra.component" (AU, per Logic / GarageBand / Ableton...) in:
     ~/Library/Audio/Plug-Ins/Components/
   Copia "Spectra.vst3" (VST3, per Cubase / Studio One / Reaper / Ableton...) in:
     ~/Library/Audio/Plug-Ins/VST3/
   (Nel Finder: menu Vai > Vai alla cartella... e incolla il percorso.)
3. I plugin non sono firmati da Apple: se macOS li blocca, apri il Terminale e scrivi
     xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/Spectra.component
     xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Spectra.vst3
4. Riapri la DAW ed esegui una nuova scansione dei plugin. Spectra e' nella categoria EQ.

ENGLISH - Installation
1. Quit your DAW.
2. Copy "Spectra.component" (AU) to ~/Library/Audio/Plug-Ins/Components/
   and "Spectra.vst3" (VST3) to ~/Library/Audio/Plug-Ins/VST3/
   (Finder: Go > Go to Folder... and paste the path.)
3. The plugins are not notarized by Apple: if macOS blocks them, run in Terminal
     xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/Spectra.component
     xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Spectra.vst3
4. Reopen your DAW and rescan plugins. Spectra is listed under EQ.

Open source - GNU AGPLv3 - vedi / see LICENSE.txt, NOTICE.txt, SOURCE.txt
https://github.com/SinnerboyGG/Spectra-by-SinnerboyGG
