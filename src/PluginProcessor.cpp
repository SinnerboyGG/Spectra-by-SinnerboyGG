// Spectra by SinnerboyGG - Copyright (C) 2026 SinnerboyGG
// SPDX-License-Identifier: AGPL-3.0-only - vedi LICENSE e NOTICE
#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace spectra
{
namespace { constexpr int stateVersion = 1; }

SpectraProcessor::SpectraProcessor()
    : AudioProcessor (BusesProperties()
          .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
          .withOutput ("Output",    juce::AudioChannelSet::stereo(), true)
          // Sidechain per l'analisi e, opzionalmente per banda, per la detection dinamica.
          // Mai nell'uscita. Attivo di default: alcune DAW (es. Ableton, Studio One) non
          // offrono il routing se il bus parte disattivato.
          .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "SpectraState", createParameterLayout()),
      params (apvts)
{
    for (auto* id : { ids::oversampling, ids::phaseMode, ids::lpQuality })
        apvts.addParameterListener (id, this);
}

SpectraProcessor::~SpectraProcessor()
{
    for (auto* id : { ids::oversampling, ids::phaseMode, ids::lpQuality })
        apvts.removeParameterListener (id, this);
    cancelPendingUpdate();
    linearPhase.reset(); // ferma il thread di lavoro prima di tutto il resto
}

bool SpectraProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainIn = layouts.getMainInputChannelSet(), mainOut = layouts.getMainOutputChannelSet();
    if (mainIn != mainOut) return false;
    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo()) return false;

    // Sidechain: assente/disattivato, mono o stereo (indipendente dal main).
    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

namespace
{
// Filtri half-band FIR equiripple a fase lineare (polifase), progettati per uno studio:
//  - stadio 2x: banda passante piatta fino a ~20 kHz anche a 44,1 kHz (transizione 0,04
//    normalizzata, centrata su Nyquist dell'host), attenuazione 110 dB;
//  - stadio 4x: lavora gia' sovracampionato, la transizione puo' essere larga. Up e down
//    hanno transizioni diverse (0,10 / 0,12) scelte apposta perche' la latenza totale sia un
//    numero INTERO di campioni (106): cosi' JUCE non deve aggiungere un ritardo frazionario
//    (allpass di Thiran), che sfaserebbe il wet rispetto al dry in alto e creerebbe un comb nel Mix.
// La latenza viene dichiarata alla DAW.
std::unique_ptr<juce::dsp::Oversampling<double>> makeOversampler (int factor, int maxBlock)
{
    using OS = juce::dsp::Oversampling<double>;
    auto os = std::make_unique<OS> (2);
    os->addOversamplingStage (OS::filterHalfBandFIREquiripple, 0.04, -110.0, 0.04, -110.0);
    if (factor >= 4)
        os->addOversamplingStage (OS::filterHalfBandFIREquiripple, 0.10, -110.0, 0.12, -110.0);
    os->setUsingIntegerLatency (false);
    // Latenza intera per costruzione (vedi sopra): nessun ritardo frazionario sul wet.
    jassert (std::abs (os->getLatencyInSamples() - std::round (os->getLatencyInSamples())) < 1e-6);
    os->setUsingIntegerLatency (true); // rete di sicurezza: con latenza gia' intera non aggiunge nulla
    os->initProcessing ((size_t) maxBlock);
    return os;
}
} // namespace

int SpectraProcessor::requestedOversamplingFactor() const noexcept
{
    // In Linear Phase l'oversampling e' disattivato: il FIR segue gia' l'analogico fino a Nyquist.
    if ((PhaseMode) juce::roundToInt (params.phaseMode->load()) == PhaseMode::linearPhase) return 1;
    return oversamplingFactors[juce::jlimit (0, 2, juce::roundToInt (params.oversampling->load()))];
}

int SpectraProcessor::requestedModeFromParams() const noexcept
{
    if ((PhaseMode) juce::roundToInt (params.phaseMode->load()) == PhaseMode::linearPhase) return lpMode;
    return factorIndexFor (requestedOversamplingFactor());
}

int SpectraProcessor::requestedQualityFromParams() const noexcept
{
    return dsp::LinearPhaseLayout::clampQuality (juce::roundToInt (params.lpQuality->load()));
}

int SpectraProcessor::latencyFor (int mode, int quality) const noexcept
{
    return mode == lpMode ? dsp::LinearPhaseLayout::latency (quality, hostSampleRate) : latencyForFactor[(size_t) mode].load();
}

// Crea (la prima volta) e prepara il motore Linear Phase. Mai sul thread audio: alloca e
// progetta subito il kernel. Il thread di lavoro legge i parametri senza lock (atomici).
void SpectraProcessor::prepareLinearPhase (int quality)
{
    auto* engine = linearPhase.get();
    if (engine == nullptr)
    {
        linearPhase = std::make_unique<LinearPhase>();
        engine = linearPhase.get();
    }
    engine->prepare (hostSampleRate, quality, params.snapshot(), [this] { return params.snapshot(); });
    linearPhaseReady.store (engine, std::memory_order_release);
}

void SpectraProcessor::prepareToPlay (double sampleRate, int maxBlockSize)
{
    const int maxBlock = std::max (maxBlockSize, 1);
    hostSampleRate = sampleRate;
    currentSampleRate = sampleRate;

    // Tutto cio' che alloca avviene qui, mai sul thread audio.
    int maxLatency = dsp::LinearPhaseLayout::latency (dsp::LinearPhaseLayout::numQualities - 1, sampleRate);
    for (int idx = 1; idx < 3; ++idx)
    {
        oversamplers[(size_t) idx] = makeOversampler (oversamplingFactors[idx], maxBlock);
        sideOversamplers[(size_t) idx] = makeOversampler (oversamplingFactors[idx], maxBlock);
        latencyForFactor[(size_t) idx] = (int) std::lround (oversamplers[(size_t) idx]->getLatencyInSamples());
        maxLatency = std::max (maxLatency, latencyForFactor[(size_t) idx].load());
    }
    dryScratch.setSize (2, maxBlock, false, true, true);
    workScratch.setSize (2, maxBlock, false, true, true);
    sideScratch.setSize (2, maxBlock, false, true, true);
    monoScratch.setSize (3, maxBlock, false, true, true);

    const auto p = params.snapshot();
    mixer.prepare (sampleRate, maxLatency, { p.mixPercent * 0.01, p.outputGainDb, p.bypass });
    sideDelay.prepare (maxLatency);
    eq.setParams (p);

    const int mode = requestedModeFromParams(), quality = requestedQualityFromParams();
    // Il motore Linear Phase (memoria + thread di lavoro) esiste solo se la modalita' e' stata usata.
    if (mode == lpMode || linearPhase != nullptr)
    {
        prepareLinearPhase (quality);
        linearPhase->setEnabled (mode == lpMode);
    }
    requestedMode = mode;
    requestedQuality = quality;
    tailSeconds = mode == lpMode ? dsp::LinearPhaseLayout::kernelLength (quality, sampleRate) / sampleRate : 0.0;
    switchingMode = false;
    activateMode (mode, quality);
    // Zero Latency senza oversampling (default): latenza 0, come sempre.
    setLatencySamples (latencyFor (mode, quality));
}

void SpectraProcessor::activateMode (int mode, int quality) noexcept
{
    activeMode = mode;
    int latency = 0;
    if (mode == lpMode)
    {
        auto* engine = linearPhaseReady.load (std::memory_order_acquire);
        engine->activate (quality); // kernel gia' pronto (vedi modeReady) o sincrono in offline
        latency = engine->getLatency();
        eqSampleRate = hostSampleRate;
        linearPhaseActive = true;
    }
    else
    {
        const double rate = hostSampleRate * oversamplingFactors[mode];
        eqSampleRate = rate;
        eq.prepare (rate); // smoothing e tempi della dinamica sono in ms: coerenti a ogni rate
        if (auto* os = oversamplers[(size_t) mode].get()) os->reset();
        if (auto* os = sideOversamplers[(size_t) mode].get()) os->reset();
        sideOversamplerRunning = false;
        latency = latencyForFactor[(size_t) mode];
        linearPhaseActive = false;
    }
    mixer.setDelay (latency);
    sideDelay.setDelay (latency);
    activeLatencySamples = latency;
}

// Thread audio: la modalita' richiesta si puo' attivare subito (kernel LP gia' calcolato)?
bool SpectraProcessor::modeReady (int mode, int quality) noexcept
{
    if (mode != lpMode) return true;
    auto* engine = linearPhaseReady.load (std::memory_order_acquire);
    return engine != nullptr && engine->pollReadyFor (quality);
}

void SpectraProcessor::updateProcessingMode()
{
    const int mode = requestedModeFromParams(), quality = requestedQualityFromParams();
    if (mode == lpMode)
    {
        // Prima volta in Linear Phase: il motore nasce qui (thread dei messaggi), con il kernel.
        if (linearPhase == nullptr) prepareLinearPhase (quality);
        linearPhase->requestQuality (quality); // il worker prepara in anticipo il nuovo kernel
        linearPhase->setEnabled (true);
    }
    else if (linearPhase != nullptr)
    {
        linearPhase->setEnabled (false);
    }
    requestedQuality = quality;
    requestedMode = mode;
    tailSeconds = mode == lpMode ? dsp::LinearPhaseLayout::kernelLength (quality, hostSampleRate) / hostSampleRate : 0.0;
    // La latenza cambia SOLO qui (cambio di modalita'), mai per automazione.
    setLatencySamples (latencyFor (mode, quality));
}

void SpectraProcessor::reset()
{
    eq.reset();
    mixer.reset();
    if (activeMode == lpMode)
        if (auto* engine = linearPhaseReady.load (std::memory_order_acquire)) engine->reset();
    for (auto& os : oversamplers) if (os != nullptr) os->reset();
    for (auto& os : sideOversamplers) if (os != nullptr) os->reset();
    sideOversamplerRunning = false;
}

void SpectraProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)  { process (buffer, false); }
void SpectraProcessor::processBlock (juce::AudioBuffer<double>& buffer, juce::MidiBuffer&) { process (buffer, false); }

// Alcune DAW usano il proprio bypass invece del nostro parametro: elaboriamo
// comunque con bypass forzato, cosi' la transizione resta morbida e la latenza
// identica in entrambi gli stati (il dry passa nella stessa linea di ritardo).
void SpectraProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)  { process (buffer, true); }
void SpectraProcessor::processBlockBypassed (juce::AudioBuffer<double>& buffer, juce::MidiBuffer&) { process (buffer, true); }

juce::AudioProcessorParameter* SpectraProcessor::getBypassParameter() const
{
    return apvts.getParameter (ids::bypass);
}

template <typename T>
void SpectraProcessor::process (juce::AudioBuffer<T>& buffer, bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int maxChunk = workScratch.getNumSamples();
    if (n == 0 || maxChunk == 0) return; // blocchi vuoti / non ancora preparato

    auto mainBus = getBusBuffer (buffer, true, 0);
    const int numCh = std::min (mainBus.getNumChannels(), dsp::DryWetMixer::maxChannels);
    // Canali di uscita in eccesso (non dovrebbe accadere con layout validi): silenzio.
    for (int c = getTotalNumInputChannels(); c < getTotalNumOutputChannels(); ++c)
        buffer.clear (c, 0, n);

    // --- Sidechain (analisi + detection dinamica opzionale per banda; MAI mixato nell'uscita) ---
    auto side = getBusBuffer (buffer, true, 1);
    const bool sideOn = side.getNumChannels() > 0 && getBus (true, 1)->isEnabled();
    if (! sideOn)
    {
        sideStatus = (int) SideStatus::notConnected;
    }
    else
    {
        // Alcuni host, con sidechain non instradato, passano lo stesso buffer del main.
        const bool mirrors = numCh > 0 && (side.getReadPointer (0) == mainBus.getReadPointer (0)
            || std::equal (side.getReadPointer (0), side.getReadPointer (0) + n, mainBus.getReadPointer (0)));
        const auto mag = (float) side.getMagnitude (0, n);
        sideSilentSamples = mag > 1.0e-5f ? 0 : sideSilentSamples + n;
        const bool silent = sideSilentSamples > (int) (currentSampleRate.load() * 0.5);
        sideStatus = (int) (mirrors && mag > 0.0f ? SideStatus::mirrorsMain : silent ? SideStatus::silent : SideStatus::active);
    }

    // Host che superano maxBlockSize: si elabora a pezzi, mai allocare sul thread audio.
    for (int start = 0; start < n; start += maxChunk)
    {
        const int len = std::min (maxChunk, n - start);
        T* io[dsp::DryWetMixer::maxChannels] = {};
        for (int c = 0; c < numCh; ++c) io[c] = mainBus.getWritePointer (c, start);
        processChunk (io, numCh, len, sideOn ? &side : nullptr, start, forceBypass);
    }

    auto* engine = activeMode == lpMode ? linearPhaseReady.load (std::memory_order_acquire) : nullptr;
    for (int b = 0; b < numBands; ++b)
    {
        dynamicGainDb[(size_t) b].store ((float) (engine != nullptr ? engine->dynamicDeltaDb (b) : eq.dynamicDeltaDb (b)),
                                         std::memory_order_relaxed);
        detectorLevelDb[(size_t) b].store ((float) (engine != nullptr ? engine->detectorLevelDb (b) : eq.detectorLevelDb (b)),
                                           std::memory_order_relaxed);
    }
}

template <typename T>
void SpectraProcessor::processChunk (T* const* io, int numCh, int n, const juce::AudioBuffer<T>* side,
                                     int sideOffset, bool forceBypass)
{
    auto monoSum = [n] (const T* const* src, int chs, float* dst)
    {
        juce::FloatVectorOperations::clear (dst, n);
        const float scale = 1.0f / (float) std::max (chs, 1);
        for (int c = 0; c < chs; ++c)
            for (int i = 0; i < n; ++i) dst[i] += (float) src[c][i] * scale;
    };

    // Sidechain in double, NON ritardato: ingresso dei detector delle bande in modalita'
    // Sidechain. Copiato prima di scrivere io (alcuni host passano lo stesso buffer del main).
    int scCh = 0;
    const double* scIn[dsp::DryWetMixer::maxChannels] = {};
    if (side != nullptr)
    {
        scCh = std::min (side->getNumChannels(), dsp::DryWetMixer::maxChannels);
        for (int c = 0; c < scCh; ++c)
        {
            const T* src = side->getReadPointer (c, sideOffset);
            auto* d = sideScratch.getWritePointer (c);
            for (int i = 0; i < n; ++i) d[i] = (double) src[i];
            scIn[c] = d;
        }
    }

    // Tap sidechain, ritardato quanto l'uscita: i conflitti restano allineati al segnale elaborato.
    if (side != nullptr)
    {
        const T* sp[dsp::DryWetMixer::maxChannels] = {};
        const int sc = scCh;
        for (int c = 0; c < sc; ++c) sp[c] = side->getReadPointer (c, sideOffset);
        auto* dst = monoScratch.getWritePointer (2);
        monoSum (sp, sc, dst);
        sideDelay.process (dst, n);
        fifoSide.push (dst, n);
    }

    // Copia del dry (originale) e del segnale da elaborare, sempre in double.
    double* work[dsp::DryWetMixer::maxChannels] = {};
    const double* dry[dsp::DryWetMixer::maxChannels] = {};
    for (int c = 0; c < numCh; ++c)
    {
        work[c] = workScratch.getWritePointer (c);
        auto* d = dryScratch.getWritePointer (c);
        for (int i = 0; i < n; ++i) d[i] = work[c][i] = (double) io[c][i];
        dry[c] = d;
    }

    // Cambio di modalita' richiesto: dissolvenza in uscita, poi switch a uscita silenziata.
    // In Linear Phase si aspetta che il kernel della nuova qualita' sia pronto (worker).
    auto* lpEngine = linearPhaseReady.load (std::memory_order_acquire);
    if (lpEngine != nullptr) lpEngine->setOffline (isNonRealtime()); // bounce: kernel sincroni
    {
        const int rm = requestedMode.load (std::memory_order_relaxed), rq = requestedQuality.load (std::memory_order_relaxed);
        const bool differs = rm != activeMode || (rm == lpMode && lpEngine != nullptr && lpEngine->getActiveQuality() != rq);
        if (differs && ! switchingMode && modeReady (rm, rq))
        {
            mixer.fadeOut();
            switchingMode = true;
            switchToMode = rm;
            switchToQuality = rq;
        }
    }

    auto p = params.snapshot();
    p.bypass = p.bypass || forceBypass;
    eq.setParams (p);

    bool wetIsIdentity = false;
    if (activeMode == lpMode)
    {
        lpEngine->setParams (p);
        // Linear Phase: sidechain non ritardato nello stesso percorso del detector (stesso lookahead).
        if (numCh > 0) lpEngine->process (work, numCh, n, scCh > 0 ? scIn : nullptr, scCh);
        wetIsIdentity = lpEngine->isIdentity();
    }
    else if (numCh > 0)
    {
        if (auto* os = oversamplers[(size_t) activeMode].get(); os != nullptr && activeMode > 0)
        {
            juce::dsp::AudioBlock<double> block (work, (size_t) numCh, (size_t) n);
            auto up = os->processSamplesUp (block);
            double* upCh[dsp::DryWetMixer::maxChannels] = {};
            for (int c = 0; c < numCh; ++c) upCh[c] = up.getChannelPointer ((size_t) c);
            // Sidechain sovracampionato con un oversampler identico: stesso ritardo del main,
            // detector allineati. Solo se qualche banda lo usa (stato azzerato alla ripresa).
            const double* scUp[dsp::DryWetMixer::maxChannels] = {};
            int scUpCh = 0;
            auto* sos = sideOversamplers[(size_t) activeMode].get();
            if (scCh > 0 && sos != nullptr && eq.usesSidechain())
            {
                if (! sideOversamplerRunning) { sos->reset(); sideOversamplerRunning = true; }
                juce::dsp::AudioBlock<double> sblock (sideScratch.getArrayOfWritePointers(), (size_t) scCh, (size_t) n);
                auto sup = sos->processSamplesUp (sblock);
                scUpCh = scCh;
                for (int c = 0; c < scCh; ++c) scUp[c] = sup.getChannelPointer ((size_t) c);
            }
            else
            {
                sideOversamplerRunning = false;
            }
            eq.process (upCh, numCh, (int) up.getNumSamples(), scUpCh > 0 ? scUp : nullptr, scUpCh);
            os->processSamplesDown (block);
        }
        else
        {
            eq.process (work, numCh, n, scCh > 0 ? scIn : nullptr, scCh);
        }
    }
    if (activeMode != lpMode) wetIsIdentity = eq.isIdentity();

    const dsp::MixParams mp { p.mixPercent * 0.01, p.outputGainDb, p.bypass };
    mixer.process (dry, work, numCh, n, mp, wetIsIdentity, monoScratch.getWritePointer (1), monoScratch.getWritePointer (0));
    fifoPre.push (monoScratch.getReadPointer (0), n);  // dry ritardato: allineato al Post
    fifoPost.push (monoScratch.getReadPointer (1), n);

    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i) io[c][i] = (T) work[c][i];

    if (switchingMode && mixer.isSilent())
    {
        // Nel frattempo la richiesta puo' essere cambiata: si attiva solo uno stato pronto,
        // altrimenti si resta in silenzio finche' il kernel arriva (mai calcoli qui in tempo reale).
        const int rm = requestedMode.load (std::memory_order_relaxed), rq = requestedQuality.load (std::memory_order_relaxed);
        if (modeReady (rm, rq))
        {
            switchToMode = rm;
            switchToQuality = rq;
        }
        if (modeReady (switchToMode, switchToQuality))
        {
            activateMode (switchToMode, switchToQuality);
            mixer.fadeIn();
            switchingMode = false;
        }
    }
}

juce::AudioProcessorEditor* SpectraProcessor::createEditor() { return new SpectraEditor (*this); }

void SpectraProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("stateVersion", stateVersion, nullptr);
    state.setProperty ("pluginVersion", JucePlugin_VersionString, nullptr);
    state.setProperty ("editorW", editorWidth.load(), nullptr);
    state.setProperty ("editorH", editorHeight.load(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void SpectraProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    auto state = juce::ValueTree::fromXml (*xml);
    // Qui in futuro: migrazioni in base a state["stateVersion"].
    editorWidth  = (int) state.getProperty ("editorW", editorWidth.load());
    editorHeight = (int) state.getProperty ("editorH", editorHeight.load());
    apvts.replaceState (state);
}
} // namespace spectra

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new spectra::SpectraProcessor(); }
