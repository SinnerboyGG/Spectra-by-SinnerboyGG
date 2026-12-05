// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#include "WelcomeOverlay.h"
#include "LookAndFeel.h"

namespace spectra::ui
{
// ---------------------------------------------------------------- preferenze
static juce::File& fileOverride()
{
    static juce::File f; // usato solo sul thread UI
    return f;
}

bool WelcomePrefs::onUiThread()
{
    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    return mm != nullptr && mm->isThisTheMessageThread();
}

static juce::PropertiesFile::Options prefsOptions()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "Spectra";
    o.folderName = "SinnerboyGG";
    o.filenameSuffix = "settings";
    o.osxLibrarySubFolder = "Application Support";
    o.millisecondsBeforeSaving = -1; // salvataggio esplicito, sincrono, sul thread UI
    return o;
}

juce::File WelcomePrefs::getFile()
{
    if (onUiThread() && fileOverride() != juce::File())
        return fileOverride();
    return prefsOptions().getDefaultFile();
}

void WelcomePrefs::setFileOverrideForTesting (const juce::File& f)
{
    if (onUiThread())
        fileOverride() = f;
}

static std::unique_ptr<juce::PropertiesFile> openPrefs()
{
    if (! WelcomePrefs::onUiThread())
        return nullptr;
    return std::make_unique<juce::PropertiesFile> (WelcomePrefs::getFile(), prefsOptions());
}

bool WelcomePrefs::getShowWelcome()
{
    auto p = openPrefs();
    return p == nullptr || p->getBoolValue (keyShow, true);
}

void WelcomePrefs::setShowWelcome (bool show)
{
    if (auto p = openPrefs())
    {
        p->setValue (keyShow, show);
        p->saveIfNeeded();
    }
}

WelcomeLang WelcomePrefs::languageFromSystem (const juce::String& displayLanguage)
{
    return displayLanguage.trim().startsWithIgnoreCase ("it") ? WelcomeLang::it : WelcomeLang::en;
}

WelcomeLang WelcomePrefs::getLanguage()
{
    if (auto p = openPrefs())
    {
        const auto v = p->getValue (keyLang);
        if (v == "it") return WelcomeLang::it;
        if (v == "en") return WelcomeLang::en;
    }
    return languageFromSystem (juce::SystemStats::getDisplayLanguage());
}

void WelcomePrefs::setLanguage (WelcomeLang l)
{
    if (auto p = openPrefs())
    {
        p->setValue (keyLang, l == WelcomeLang::it ? "it" : "en");
        p->saveIfNeeded();
    }
}

// ---------------------------------------------------------------- testi
namespace
{
enum class Style { normal, bold, signature, red, note };
struct Run { Style style; const char* utf8; };
struct Texts
{
    std::vector<std::vector<Run>> paragraphs; // il primo e' il titolo
    const char* dontShow;
    const char* start;
};

const Texts& texts (WelcomeLang l)
{
    static const Texts it {
        { { { Style::bold, "Benvenuto in Spectra" }, { Style::signature, ", by SinnerboyGG" } },
          { { Style::bold, "Analisi dei conflitti. " },
            { Style::normal, "Invia al sidechain di Spectra la traccia con cui il tuo suono compete. Spectra confronta "
                             "i due spettri ed evidenzia in " },
            { Style::red, "rosso" },
            { Style::normal, " le frequenze in cui risuonano e si coprono a vicenda." } },
          { { Style::bold, "PRE / POST. " },
            { Style::normal, "In POST lo spettro mostra il suono dopo l'EQ: tagliando una zona rossa vedi il conflitto "
                             "calare in tempo reale." } },
          { { Style::bold, "Dinamica dal sidechain. " },
            { Style::normal, "Ogni banda dinamica pu\xc3\xb2 reagire al tuo segnale (INT) o alla traccia in sidechain (SC), "
                             "per fare spazio solo in quella zona e solo quando serve." } },
          { { Style::note, "Il sidechain non viene mai mixato nel suono." } } },
        "Non mostrare pi\xc3\xb9", "Inizia"
    };
    static const Texts en {
        { { { Style::bold, "Welcome to Spectra" }, { Style::signature, ", by SinnerboyGG" } },
          { { Style::bold, "Conflict analysis. " },
            { Style::normal, "Send the track your sound competes with to Spectra's sidechain. Spectra compares the two "
                             "spectra and highlights in " },
            { Style::red, "red" },
            { Style::normal, " the frequencies where they resonate and mask each other." } },
          { { Style::bold, "PRE / POST. " },
            { Style::normal, "In POST the analyzer shows your sound after the EQ: cut a red area and watch the conflict "
                             "fade in real time." } },
          { { Style::bold, "Sidechain dynamics. " },
            { Style::normal, "Each dynamic band can react to your own signal (INT) or to the sidechain track (SC), "
                             "making room only in that range and only when needed." } },
          { { Style::note, "The sidechain is never mixed into your sound." } } },
        "Don't show again", "Get started"
    };
    return l == WelcomeLang::it ? it : en;
}

juce::String str (const char* utf8) { return juce::String (juce::CharPointer_UTF8 (utf8)); }
} // namespace

// ---------------------------------------------------------------- overlay
WelcomeOverlay::WelcomeOverlay()
{
    setInterceptsMouseClicks (true, true); // lo sfondo assorbe i click (non chiude, non passa all'editor)
    for (auto* f : { &flagIt, &flagEn })
    {
        f->setClickingTogglesState (false);
        f->setMouseCursor (juce::MouseCursor::PointingHandCursor);
        f->onClick = [this, f] { chooseLanguage (f->lang); };
        addAndMakeVisible (f);
    }
    closeButton.onClick = [this] { close(); };
    closeButton.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    startButton.onClick = [this] { close(); };
    startButton.setColour (juce::TextButton::buttonColourId, colours::accent.darker (0.25f));
    startButton.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
    dontShow.setColour (juce::ToggleButton::textColourId, colours::dim.brighter (0.3f));
    for (juce::Component* c : { (juce::Component*) &closeButton, (juce::Component*) &startButton, (juce::Component*) &dontShow })
        addAndMakeVisible (c);
    setLanguage (WelcomeLang::en);
}

void WelcomeOverlay::showIfWanted()
{
    setLanguage (WelcomePrefs::getLanguage());
    const bool show = WelcomePrefs::getShowWelcome();
    dontShow.setToggleState (! show, juce::dontSendNotification);
    setVisible (show);
    if (show) toFront (false);
}

void WelcomeOverlay::open()
{
    setLanguage (WelcomePrefs::getLanguage());
    dontShow.setToggleState (! WelcomePrefs::getShowWelcome(), juce::dontSendNotification);
    setVisible (true);
    toFront (false);
}

void WelcomeOverlay::close()
{
    const bool show = ! dontShow.getToggleState();
    if (show != WelcomePrefs::getShowWelcome())
        WelcomePrefs::setShowWelcome (show);
    setVisible (false);
}

void WelcomeOverlay::setLanguage (WelcomeLang l)
{
    lang = l;
    flagIt.setToggleState (l == WelcomeLang::it, juce::dontSendNotification);
    flagEn.setToggleState (l == WelcomeLang::en, juce::dontSendNotification);
    const auto& t = texts (l);
    dontShow.setButtonText (str (t.dontShow));
    startButton.setButtonText (str (t.start));
    resized();
    repaint();
}

void WelcomeOverlay::chooseLanguage (WelcomeLang l)
{
    setLanguage (l);
    WelcomePrefs::setLanguage (l);
}

juce::String WelcomeOverlay::getPlainText() const
{
    const auto& t = texts (lang);
    juce::StringArray lines;
    for (auto& p : t.paragraphs)
    {
        juce::String s;
        for (auto& r : p) s << str (r.utf8);
        lines.add (s);
    }
    lines.add (str (t.dontShow));
    lines.add (str (t.start));
    return lines.joinIntoString ("\n");
}

juce::AttributedString WelcomeOverlay::buildText() const
{
    juce::AttributedString as;
    as.setWordWrap (juce::AttributedString::byWord);
    as.setLineSpacing (3.0f);
    const auto& paras = texts (lang).paragraphs;
    for (size_t i = 0; i < paras.size(); ++i)
    {
        const bool title = i == 0;
        const float size = title ? 19.0f : 13.5f;
        for (auto& r : paras[i])
        {
            juce::Font f { juce::FontOptions (size, juce::Font::plain) };
            juce::Colour c = colours::text.withAlpha (0.88f);
            switch (r.style)
            {
                case Style::bold:      f = juce::FontOptions (size, juce::Font::bold); c = colours::text; break;
                case Style::signature: f = juce::FontOptions (size * 0.8f, juce::Font::italic); c = colours::accent.brighter (0.25f); break;
                case Style::red:       f = juce::FontOptions (size, juce::Font::bold); c = colours::conflict.brighter (0.15f); break;
                case Style::note:      f = juce::FontOptions (size, juce::Font::italic); c = colours::dim.brighter (0.2f); break;
                case Style::normal:    break;
            }
            as.append (str (r.utf8), f, c);
        }
        if (i + 1 < paras.size())
            as.append ("\n\n", juce::FontOptions (title ? 9.0f : 7.0f), colours::text);
    }
    return as;
}

juce::Rectangle<float> WelcomeOverlay::panelBounds() const
{
    const auto b = getLocalBounds().toFloat();
    const float w = std::min (640.0f, b.getWidth() - 40.0f), h = std::min (382.0f, b.getHeight() - 40.0f);
    return juce::Rectangle<float> (w, h).withCentre (b.getCentre());
}

void WelcomeOverlay::resized()
{
    auto p = panelBounds().reduced (28.0f, 22.0f);
    auto top = p.removeFromTop (44.0f);
    closeButton.setBounds (juce::Rectangle<float> (24.0f, 24.0f).withCentre ({ panelBounds().getRight() - 22.0f, panelBounds().getY() + 22.0f }).toNearestInt());
    auto flagRow = top.removeFromRight (88.0f).withTrimmedRight (14.0f);
    flagEn.setBounds (flagRow.removeFromRight (34.0f).withSizeKeepingCentre (34.0f, 22.0f).toNearestInt());
    flagRow.removeFromRight (8.0f);
    flagIt.setBounds (flagRow.removeFromRight (34.0f).withSizeKeepingCentre (34.0f, 22.0f).toNearestInt());
    logoArea = top.withWidth (std::min (300.0f, top.getWidth())).reduced (0.0f, 4.0f);

    legalArea = p.removeFromBottom (14.0f);
    p.removeFromBottom (2.0f);
    auto bottom = p.removeFromBottom (36.0f);
    startButton.setBounds (bottom.removeFromRight (136.0f).withSizeKeepingCentre (136.0f, 32.0f).toNearestInt());
    dontShow.setBounds (bottom.removeFromLeft (240.0f).withSizeKeepingCentre (240.0f, 26.0f).toNearestInt());
    p.removeFromTop (14.0f);
    p.removeFromBottom (10.0f);
    textArea = p;
}

void WelcomeOverlay::paint (juce::Graphics& g)
{
    // Sfondo scurito: l'editor resta visibile, attenuato.
    g.fillAll (colours::bgBottom.withAlpha (0.72f));
    const auto pb = panelBounds();
    juce::ColourGradient glow (colours::accent.withAlpha (0.18f), pb.getCentreX(), pb.getY(),
                               colours::accent.withAlpha (0.0f), pb.getCentreX(), pb.getY() + pb.getHeight() * 0.9f, true);
    g.setGradientFill (glow);
    g.fillRect (pb.expanded (80.0f));
    drawGlassPanel (g, pb, 16.0f, colours::panel.brighter (0.05f));
    // Filo con il gradiente della firma sotto l'intestazione.
    const float lineY = logoArea.getBottom() + 8.0f;
    g.setGradientFill (juce::ColourGradient (colours::accent.withAlpha (0.7f), textArea.getX(), 0,
                                             colours::accent2.withAlpha (0.0f), textArea.getRight(), 0, false));
    g.fillRect (juce::Rectangle<float> (textArea.getX(), lineY, textArea.getWidth(), 1.0f));

    drawLogo (g, logoArea);
    juce::TextLayout tl;
    tl.createLayout (buildText(), textArea.getWidth());
    tl.draw (g, textArea.withHeight (std::max (textArea.getHeight(), tl.getHeight())));

    // Avvisi legali appropriati (AGPLv3, sezione 5d): una riga piccola e discreta.
    g.setColour (colours::dim.withAlpha (0.75f));
    g.setFont (juce::FontOptions (10.0f));
    g.drawText (juce::String (juce::CharPointer_UTF8 ("Open source \xc2\xb7 AGPLv3 \xc2\xb7 github.com/SinnerboyGG/Spectra-by-SinnerboyGG")),
                legalArea, juce::Justification::centred, true);
}

// Bandierine disegnate con primitive (niente emoji: supporto dei font variabile tra OS e DAW).
void WelcomeOverlay::Flag::paintButton (juce::Graphics& g, bool over, bool)
{
    const auto r = getLocalBounds().toFloat().reduced (3.0f);
    const bool active = getToggleState();
    if (active)
    {
        g.setColour (colours::accent.withAlpha (0.45f));
        g.fillRoundedRectangle (r.expanded (2.5f), 5.0f);
    }
    {
        juce::Graphics::ScopedSaveState s (g);
        juce::Path clip; clip.addRoundedRectangle (r, 2.5f);
        g.reduceClipRegion (clip);
        if (lang == WelcomeLang::it)
        {
            const float w = r.getWidth() / 3.0f;
            g.setColour (juce::Colour (0xff009246)); g.fillRect (r.withWidth (w));
            g.setColour (juce::Colour (0xfff1f2f1)); g.fillRect (r.withX (r.getX() + w).withWidth (w));
            g.setColour (juce::Colour (0xffce2b37)); g.fillRect (r.withX (r.getX() + 2 * w).withWidth (w + 1.0f));
        }
        else
        {
            const float sh = r.getHeight() / 13.0f;
            g.setColour (juce::Colour (0xfff5f5f5)); g.fillRect (r);
            g.setColour (juce::Colour (0xffb22234));
            for (int i = 0; i < 13; i += 2)
                g.fillRect (juce::Rectangle<float> (r.getX(), r.getY() + sh * (float) i, r.getWidth(), sh));
            const auto canton = juce::Rectangle<float> (r.getX(), r.getY(), r.getWidth() * 0.42f, sh * 7.0f);
            g.setColour (juce::Colour (0xff3c3b6e)); g.fillRect (canton);
            g.setColour (juce::Colours::white.withAlpha (0.9f)); // stelle stilizzate: griglia di punti
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 3; ++col)
                    g.fillEllipse (juce::Rectangle<float> (1.1f, 1.1f).withCentre ({ canton.getX() + canton.getWidth() * (0.2f + 0.3f * (float) col),
                                                                                     canton.getY() + canton.getHeight() * (0.22f + 0.28f * (float) row) }));
        }
        // Leggero riflesso lucido.
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.22f), 0, r.getY(),
                                                 juce::Colours::white.withAlpha (0.0f), 0, r.getCentreY(), false));
        g.fillRect (r.withHeight (r.getHeight() * 0.5f));
    }
    if (! active)
    {
        g.setColour (colours::bgBottom.withAlpha (over ? 0.2f : 0.45f));
        g.fillRoundedRectangle (r, 2.5f);
    }
    g.setColour (active ? colours::accent.brighter (0.5f) : juce::Colours::white.withAlpha (0.25f));
    g.drawRoundedRectangle (r.expanded (active ? 1.0f : 0.0f), 3.0f, active ? 1.6f : 1.0f);
}

void WelcomeOverlay::CloseCross::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto r = getLocalBounds().toFloat().reduced (2.0f);
    g.setColour (juce::Colours::white.withAlpha (down ? 0.18f : over ? 0.12f : 0.06f));
    g.fillEllipse (r);
    g.setColour (juce::Colours::white.withAlpha (0.18f));
    g.drawEllipse (r, 1.0f);
    const auto c = r.reduced (r.getWidth() * 0.32f);
    g.setColour (over ? colours::text : colours::dim.brighter (0.2f));
    g.drawLine ({ c.getTopLeft(), c.getBottomRight() }, 1.6f);
    g.drawLine ({ c.getBottomLeft(), c.getTopRight() }, 1.6f);
}
} // namespace spectra::ui
