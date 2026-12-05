// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_data_structures/juce_data_structures.h>

namespace spectra::ui
{
enum class WelcomeLang { it, en };

// Preferenze utente GLOBALI (non nello stato del plugin): valgono per tutte le istanze,
// DAW e progetti. File "Spectra.settings" nella cartella applicazione "SinnerboyGG".
// Ogni accesso legge/scrive il file solo sul thread UI: da qualunque altro thread i metodi
// non toccano il file (letture = valori di default, scritture ignorate).
class WelcomePrefs
{
public:
    static constexpr const char* keyShow = "showWelcome";
    static constexpr const char* keyLang = "welcomeLang";

    static juce::File getFile();
    // Solo per i test e il render check: usa un altro file (vuoto = file reale dell'utente).
    static void setFileOverrideForTesting (const juce::File&);

    static bool getShowWelcome();
    static void setShowWelcome (bool);
    // Lingua salvata; se assente quella del sistema operativo.
    static WelcomeLang getLanguage();
    static void setLanguage (WelcomeLang);
    // "it..." => italiano, altrimenti inglese.
    static WelcomeLang languageFromSystem (const juce::String& displayLanguage);

    static bool onUiThread();
};

// Riquadro di benvenuto: overlay DENTRO l'editor (nessuna finestra separata, nessun loop
// modale). Si chiude solo con "Inizia"/"Get started" o con la X; il click sullo sfondo no.
class WelcomeOverlay final : public juce::Component
{
public:
    WelcomeOverlay();

    // All'apertura dell'editor: legge le preferenze e si mostra se l'utente non l'ha escluso.
    void showIfWanted();
    // Pulsante "?": riapre sempre, senza modificare la preferenza (la checkbox mostra lo stato attuale).
    void open();
    // Chiusura (Inizia o X): salva "Non mostrare piu'" solo se e' cambiato.
    void close();

    void setLanguage (WelcomeLang);           // solo visualizzazione
    void chooseLanguage (WelcomeLang);        // scelta dell'utente: visualizza e salva
    WelcomeLang getLanguage() const noexcept { return lang; }
    juce::String getPlainText() const;        // testo visibile (titolo + paragrafi + controlli)
    juce::ToggleButton& dontShowToggle() noexcept { return dontShow; }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Flag final : public juce::Button
    {
        Flag (WelcomeLang l) : juce::Button (l == WelcomeLang::it ? "Italiano" : "English"), lang (l) {}
        void paintButton (juce::Graphics&, bool over, bool down) override;
        WelcomeLang lang;
    };
    struct CloseCross final : public juce::Button
    {
        CloseCross() : juce::Button ("close") {}
        void paintButton (juce::Graphics&, bool over, bool down) override;
    };

    juce::AttributedString buildText() const;
    juce::Rectangle<float> panelBounds() const;

    WelcomeLang lang = WelcomeLang::en;
    Flag flagIt { WelcomeLang::it }, flagEn { WelcomeLang::en };
    CloseCross closeButton;
    juce::ToggleButton dontShow;
    juce::TextButton startButton;
    juce::Rectangle<float> textArea, logoArea, legalArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WelcomeOverlay)
};
} // namespace spectra::ui
