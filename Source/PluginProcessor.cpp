#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>
#include <algorithm>

AuraMasteringSamplerAudioProcessor::AuraMasteringSamplerAudioProcessor()
#ifndef JucePlugin_PreferredChannelConfigurations
    : AudioProcessor (BusesProperties()
                      .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                      .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
#else
    : apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
#endif
{
    formatManager.registerBasicFormats();
    origSpectrum.fill (0.0f);
    sampleSpectrum.fill (0.0f);
    origWave.fill (0.0f);
    sampleWavePreview.fill (0.0f);
    vectorPoints.fill ({ 0.0f, 0.0f });
}

AuraMasteringSamplerAudioProcessor::~AuraMasteringSamplerAudioProcessor() = default;

juce::AudioProcessorValueTreeState::ParameterLayout
AuraMasteringSamplerAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    // Global & Stem Isolation
    params.push_back (std::make_unique<juce::AudioParameterBool>  ("bypass", "Bypass", false));
    params.push_back (std::make_unique<juce::AudioParameterChoice>("isolationMode", "Isolation Mode",
        juce::StringArray { "Full Mix", "Isolate Vocals", "Isolate Instruments" }, 1));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("vocalLevel", "Isolate Vocals %", 0.0f, 100.0f, 85.0f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("instLevel",  "Isolate Instruments %", 0.0f, 100.0f, 100.0f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("outputGain", "Output Gain dB",
        juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f));

    // 1) EQ
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("eqLow",  "EQ Low dB",  -12.0f, 12.0f, 0.0f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("eqMid",  "EQ Mid dB",  -12.0f, 12.0f, 0.0f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("eqHigh", "EQ High dB", -12.0f, 12.0f, 0.0f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("eqGain", "EQ Gain dB", -12.0f, 12.0f, 0.0f));
    params.push_back (std::make_unique<juce::AudioParameterChoice>("eqPreset", "EQ Preset",
        juce::StringArray { "Flat", "Melody Vocal", "High-Pass Air", "Modern Pop", "Hip-Hop Warm", "Acoustic Clarity" }, 0));

    // 2) Compression
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("compThresh",  "Comp Threshold", -40.0f, 0.0f, -18.0f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("compRatio",   "Comp Ratio",       1.0f, 12.0f, 3.0f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("compAttack",  "Comp Attack ms",   1.0f, 100.0f, 15.0f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("compRelease", "Comp Release ms", 20.0f, 500.0f, 120.0f));
    params.push_back (std::make_unique<juce::AudioParameterChoice>("compPreset", "Comp Preset",
        juce::StringArray { "Smooth", "Vocal Control", "Master Glue", "Punchy Beat", "Gentle Limit" }, 0));

    // 3) Delay
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("delayTime",     "Delay Time ms", 20.0f, 1000.0f, 280.0f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("delayFeedback", "Delay Feedback", 0.0f, 0.85f, 0.30f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("delayMix",      "Delay Mix",      0.0f, 1.0f,  0.15f));
    params.push_back (std::make_unique<juce::AudioParameterBool>  ("delayPingPong", "Delay Ping-Pong", false));
    params.push_back (std::make_unique<juce::AudioParameterChoice>("delayPreset", "Delay Preset",
        juce::StringArray { "Echo", "Vocal Slapback", "Ping-Pong Wide", "Analog Tape", "Ambient Dotted 1/8" }, 0));

    // 4) Reverb
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("revSize",    "Reverb Size",    0.0f, 1.0f, 0.45f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("revDecay",   "Reverb Decay",   0.0f, 1.0f, 0.50f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("revDamping", "Reverb Damping", 0.0f, 1.0f, 0.40f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("revMix",     "Reverb Mix",     0.0f, 1.0f, 0.20f));
    params.push_back (std::make_unique<juce::AudioParameterChoice>("revPreset", "Reverb Preset",
        juce::StringArray { "Hall", "Lush Vocal Plate", "Warm Room", "Cinema Space", "Tight Studio" }, 0));

    // 5) Stereo Imaging
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("stereoWidth", "Stereo Width %", 0.0f, 200.0f, 100.0f));
    params.push_back (std::make_unique<juce::AudioParameterChoice>("stereoPreset", "Stereo Preset",
        juce::StringArray { "Natural", "Wide", "Ultra Wide", "Focused Vocal", "Mono Check" }, 1));

    // 6) Auto-Tune
    params.push_back (std::make_unique<juce::AudioParameterChoice>("atKey", "Auto-Tune Key",
        juce::StringArray { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 8));
    params.push_back (std::make_unique<juce::AudioParameterChoice>("atScale", "Auto-Tune Scale",
        juce::StringArray { "Chromatic", "Major", "Natural Minor" }, 2));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("atRetune",   "Retune Speed", 0.0f, 1.0f, 0.35f));
    params.push_back (std::make_unique<juce::AudioParameterFloat> ("atHumanize", "Humanize",     0.0f, 1.0f, 0.50f));
    params.push_back (std::make_unique<juce::AudioParameterChoice>("atPreset", "Auto-Tune Preset",
        juce::StringArray { "Off", "Vocal Natural", "Melody Soft", "Modern Pop", "Hard Tune" }, 1));

    // Master Preset
    params.push_back (std::make_unique<juce::AudioParameterChoice>("masterPreset", "Master Preset",
        juce::StringArray { "Modern Pop", "Telugu Melody Vocal", "Acoustic Warmth", "Club Punch", "Clean Reset" }, 0));

    return { params.begin(), params.end() };
}

const juce::String AuraMasteringSamplerAudioProcessor::getName() const { return JucePlugin_Name; }
bool AuraMasteringSamplerAudioProcessor::acceptsMidi() const { return false; }
bool AuraMasteringSamplerAudioProcessor::producesMidi() const { return false; }
bool AuraMasteringSamplerAudioProcessor::isMidiEffect() const { return false; }
double AuraMasteringSamplerAudioProcessor::getTailLengthSeconds() const { return 2.0; }
int AuraMasteringSamplerAudioProcessor::getNumPrograms() { return 1; }
int AuraMasteringSamplerAudioProcessor::getCurrentProgram() { return 0; }
void AuraMasteringSamplerAudioProcessor::setCurrentProgram (int) {}
const juce::String AuraMasteringSamplerAudioProcessor::getProgramName (int) { return {}; }
void AuraMasteringSamplerAudioProcessor::changeProgramName (int, const juce::String&) {}

void AuraMasteringSamplerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;

    juce::dsp::ProcessSpec spec;
    spec.sampleRate = currentSampleRate;
    spec.maximumBlockSize = static_cast<juce::uint32> (samplesPerBlock);
    spec.numChannels = 1;

    for (auto* f : { &vocalHpL, &vocalHpR, &vocalLpL, &vocalLpR,
                     &eqLowL, &eqLowR, &eqMidL, &eqMidR, &eqHighL, &eqHighR })
    {
        f->prepare (spec);
        f->reset();
    }

    juce::dsp::ProcessSpec stereoSpec = spec;
    stereoSpec.numChannels = 2;

    compressor.prepare (stereoSpec);
    compressor.reset();

    delayL.prepare (spec);
    delayR.prepare (spec);
    delayL.reset();
    delayR.reset();

    reverb.prepare (stereoSpec);
    reverb.reset();

    pitchRingBuf.fill (0.0f);
    pitchWriteIdx = 0;
    pitchReadIdx = 0.0f;
    currentPitchRatio = 1.0f;

    updateDspParameters();
}

void AuraMasteringSamplerAudioProcessor::releaseResources() {}

#ifndef JucePlugin_PreferredChannelConfigurations
bool AuraMasteringSamplerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::mono()
        && layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

    if (layouts.getMainOutputChannelSet() != layouts.getMainInputChannelSet())
        return false;

    return true;
}
#endif

void AuraMasteringSamplerAudioProcessor::updateDspParameters()
{
    // Vocal band filters (180 Hz - 4.8 kHz focus for center-channel extraction)
    auto hpVocal = juce::dsp::IIR::Coefficients<float>::makeHighPass (currentSampleRate, 180.0f);
    auto lpVocal = juce::dsp::IIR::Coefficients<float>::makeLowPass  (currentSampleRate, 4800.0f);
    vocalHpL.coefficients = hpVocal;
    vocalHpR.coefficients = hpVocal;
    vocalLpL.coefficients = lpVocal;
    vocalLpR.coefficients = lpVocal;

    // 1) EQ coefficients
    const float lowDb  = apvts.getRawParameterValue ("eqLow")->load();
    const float midDb  = apvts.getRawParameterValue ("eqMid")->load();
    const float highDb = apvts.getRawParameterValue ("eqHigh")->load();

    auto cLow  = juce::dsp::IIR::Coefficients<float>::makeLowShelf  (currentSampleRate, 160.0f,  0.707f, juce::Decibels::decibelsToGain (lowDb));
    auto cMid  = juce::dsp::IIR::Coefficients<float>::makePeakFilter(currentSampleRate, 1400.0f, 1.0f,   juce::Decibels::decibelsToGain (midDb));
    auto cHigh = juce::dsp::IIR::Coefficients<float>::makeHighShelf (currentSampleRate, 6500.0f, 0.707f, juce::Decibels::decibelsToGain (highDb));

    eqLowL.coefficients  = cLow;  eqLowR.coefficients  = cLow;
    eqMidL.coefficients  = cMid;  eqMidR.coefficients  = cMid;
    eqHighL.coefficients = cHigh; eqHighR.coefficients = cHigh;

    // 2) Compressor
    compressor.setThreshold (apvts.getRawParameterValue ("compThresh")->load());
    compressor.setRatio     (apvts.getRawParameterValue ("compRatio")->load());
    compressor.setAttack    (apvts.getRawParameterValue ("compAttack")->load());
    compressor.setRelease   (apvts.getRawParameterValue ("compRelease")->load());

    // 3) Delay
    const float delayMs = apvts.getRawParameterValue ("delayTime")->load();
    const float delaySamples = std::clamp (static_cast<float> (delayMs * 0.001 * currentSampleRate), 1.0f, 190000.0f);
    const bool pingPong = apvts.getRawParameterValue ("delayPingPong")->load() > 0.5f;
    delayL.setDelay (delaySamples);
    delayR.setDelay (pingPong ? std::min (delaySamples * 1.5f, 190000.0f) : delaySamples);

    // 4) Reverb
    juce::dsp::Reverb::Parameters rp;
    const float sizeVal = apvts.getRawParameterValue ("revSize")->load();
    const float decayVal = apvts.getRawParameterValue ("revDecay")->load();
    rp.roomSize = std::clamp (0.5f * sizeVal + 0.5f * decayVal, 0.05f, 0.98f);
    rp.damping  = apvts.getRawParameterValue ("revDamping")->load();
    rp.wetLevel = apvts.getRawParameterValue ("revMix")->load();
    rp.dryLevel = 1.0f - (rp.wetLevel * 0.45f);
    rp.width    = 1.0f;
    rp.freezeMode = 0.0f;
    reverb.setParameters (rp);
}

float AuraMasteringSamplerAudioProcessor::estimatePitchHz()
{
    // Lightweight autocorrelation pitch estimator (80 Hz - 750 Hz vocal range)
    const int minLag = std::max (20, static_cast<int> (currentSampleRate / 750.0));
    const int maxLag = std::min (pitchBufSize / 2 - 1, static_cast<int> (currentSampleRate / 80.0));
    const int windowLen = 512;

    float bestCorr = 0.0f;
    int bestLag = 0;
    float energy = 0.0f;

    for (int i = 0; i < windowLen; ++i)
    {
        const float s = pitchRingBuf[(pitchWriteIdx - 1 - i + pitchBufSize) % pitchBufSize];
        energy += s * s;
    }

    if (energy < 0.0005f)
        return 0.0f;

    for (int lag = minLag; lag <= maxLag; lag += 2)
    {
        float corr = 0.0f;
        for (int i = 0; i < windowLen; i += 2)
        {
            const float a = pitchRingBuf[(pitchWriteIdx - 1 - i + pitchBufSize) % pitchBufSize];
            const float b = pitchRingBuf[(pitchWriteIdx - 1 - i - lag + pitchBufSize * 2) % pitchBufSize];
            corr += a * b;
        }
        if (corr > bestCorr)
        {
            bestCorr = corr;
            bestLag = lag;
        }
    }

    if (bestLag > 0 && bestCorr > energy * 0.22f)
        return static_cast<float> (currentSampleRate / static_cast<double> (bestLag));

    return 0.0f;
}

float AuraMasteringSamplerAudioProcessor::quantizeToScaleHz (float freqHz, int rootKey, int scaleType)
{
    if (freqHz <= 20.0f) return freqHz;
    const float midi = 69.0f + 12.0f * std::log2 (freqHz / 440.0f);

    static const std::array<int, 7> majorSteps { 0, 2, 4, 5, 7, 9, 11 };
    static const std::array<int, 7> minorSteps { 0, 2, 3, 5, 7, 8, 10 };

    float bestMidi = std::round (midi);
    if (scaleType != 0)
    {
        const auto& steps = (scaleType == 1) ? majorSteps : minorSteps;
        float minDist = 999.0f;
        const int baseOctave = static_cast<int> (std::floor ((midi - rootKey) / 12.0f)) * 12;
        for (int oct = -12; oct <= 12; oct += 12)
        {
            for (int step : steps)
            {
                const float candidate = static_cast<float> (baseOctave + oct + rootKey + step);
                const float d = std::abs (midi - candidate);
                if (d < minDist)
                {
                    minDist = d;
                    bestMidi = candidate;
                }
            }
        }
    }
    return 440.0f * std::pow (2.0f, (bestMidi - 69.0f) / 12.0f);
}

void AuraMasteringSamplerAudioProcessor::pushFftSample (float monoSample)
{
    fftFifo[static_cast<size_t> (fftFifoIndex++)] = monoSample;
    if (fftFifoIndex >= fftSize)
    {
        std::copy (fftFifo.begin(), fftFifo.end(), fftData.begin());
        std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);
        window.multiplyWithWindowingTable (fftData.data(), fftSize);
        forwardFFT.performFrequencyOnlyForwardTransform (fftData.data());

        std::array<float, numSpectrumBins> newBins {};
        float lowE = 0.0f, midE = 0.0f, highE = 0.0f;

        for (int b = 0; b < numSpectrumBins; ++b)
        {
            const float normPos = static_cast<float> (b) / static_cast<float> (numSpectrumBins - 1);
            const int binIdx = std::clamp (static_cast<int> (std::pow (normPos, 2.0f) * (fftSize / 2 - 1)), 1, fftSize / 2 - 1);
            const float mag = fftData[static_cast<size_t> (binIdx)] / static_cast<float> (fftSize * 0.25f);
            const float dbNorm = std::clamp ((juce::Decibels::gainToDecibels (mag + 1e-6f) + 60.0f) / 60.0f, 0.0f, 1.0f);
            newBins[static_cast<size_t> (b)] = dbNorm;

            if (b < 16)       lowE  += dbNorm;
            else if (b < 42)  midE  += dbNorm;
            else              highE += dbNorm;
        }

        origLowEnergy  = origLowEnergy  * 0.85f + (lowE  / 16.0f) * 0.15f;
        origMidEnergy  = origMidEnergy  * 0.85f + (midE  / 26.0f) * 0.15f;
        origHighEnergy = origHighEnergy * 0.85f + (highE / 22.0f) * 0.15f;

        const juce::SpinLock::ScopedLockType sl (telemetryLock);
        for (int b = 0; b < numSpectrumBins; ++b)
            origSpectrum[static_cast<size_t> (b)] = origSpectrum[static_cast<size_t> (b)] * 0.7f + newBins[static_cast<size_t> (b)] * 0.3f;

        fftFifoIndex = 0;
    }
}

void AuraMasteringSamplerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();
    if (numSamples == 0 || numChannels == 0)
        return;

    updateDspParameters();

    const bool isBypassed = apvts.getRawParameterValue ("bypass")->load() > 0.5f;

    // Optional sample audition mixing when user presses play in Sampler tab
    if (sampleLoaded.load() && samplePlaying.load())
    {
        const juce::ScopedLock sl (sampleLock);
        const int sLen = sampleBuffer.getNumSamples();
        const int sCh  = sampleBuffer.getNumChannels();
        if (sLen > 0)
        {
            int pos = sampleReadPos.load();
            for (int i = 0; i < numSamples; ++i)
            {
                const float sL = sampleBuffer.getSample (0, pos);
                const float sR = (sCh > 1) ? sampleBuffer.getSample (1, pos) : sL;
                buffer.addSample (0, i, sL * 0.8f);
                if (numChannels > 1)
                    buffer.addSample (1, i, sR * 0.8f);
                pos = (pos + 1) % sLen;
            }
            sampleReadPos.store (pos);
        }
    }

    if (isBypassed)
    {
        outputPeakL.store (buffer.getMagnitude (0, 0, numSamples));
        outputPeakR.store (numChannels > 1 ? buffer.getMagnitude (1, 0, numSamples) : outputPeakL.load());
        return;
    }

    const int isoMode    = static_cast<int> (apvts.getRawParameterValue ("isolationMode")->load());
    const float vocMix   = apvts.getRawParameterValue ("vocalLevel")->load() * 0.01f;
    const float instMix  = apvts.getRawParameterValue ("instLevel")->load() * 0.01f;
    const float eqGain   = juce::Decibels::decibelsToGain (apvts.getRawParameterValue ("eqGain")->load());
    const float fb       = apvts.getRawParameterValue ("delayFeedback")->load();
    const float dMix     = apvts.getRawParameterValue ("delayMix")->load();
    const bool pingPong  = apvts.getRawParameterValue ("delayPingPong")->load() > 0.5f;
    const float width    = apvts.getRawParameterValue ("stereoWidth")->load() * 0.01f;
    const float outGain  = juce::Decibels::decibelsToGain (apvts.getRawParameterValue ("outputGain")->load());

    const int atPreset   = static_cast<int> (apvts.getRawParameterValue ("atPreset")->load());
    const int atKey      = static_cast<int> (apvts.getRawParameterValue ("atKey")->load());
    const int atScale    = static_cast<int> (apvts.getRawParameterValue ("atScale")->load());
    const float atRetune = apvts.getRawParameterValue ("atRetune")->load();
    const float atHuman  = apvts.getRawParameterValue ("atHumanize")->load();

    float sumSq = 0.0f;
    float midSq = 0.0f;
    float sideSq = 0.0f;
    float preCompSum = 0.0f;
    float postCompSum = 0.0f;

    // 0) Stem Isolation + 1) EQ + 6) Auto-Tune + 2) Compressor + 3) Delay + 5) Stereo
    for (int i = 0; i < numSamples; ++i)
    {
        float inL = buffer.getSample (0, i);
        float inR = (numChannels > 1) ? buffer.getSample (1, i) : inL;

        // Track incoming dry telemetry before mastering
        const float rawMono = 0.5f * (inL + inR);
        sumSq += rawMono * rawMono;
        const float rawMid  = 0.5f * (inL + inR);
        const float rawSide = 0.5f * (inL - inR);
        midSq  += rawMid * rawMid;
        sideSq += rawSide * rawSide;
        pushFftSample (rawMono);

        // Stem Isolation (Mid-Side + Vocal Bandpass)
        float midFiltered = vocalLpL.processSample (vocalHpL.processSample (rawMid));
        float vocalEstL = midFiltered;
        float vocalEstR = midFiltered;
        float instEstL  = inL - midFiltered;
        float instEstR  = inR - midFiltered;

        float l = inL, r = inR;
        if (isoMode == 1) // Isolate Vocals focus
        {
            l = vocalEstL * vocMix + instEstL * (1.0f - vocMix) * 0.15f;
            r = vocalEstR * vocMix + instEstR * (1.0f - vocMix) * 0.15f;
        }
        else if (isoMode == 2) // Isolate Instruments focus
        {
            l = instEstL * instMix + vocalEstL * (1.0f - instMix) * 0.15f;
            r = instEstR * instMix + vocalEstR * (1.0f - instMix) * 0.15f;
        }
        else
        {
            l = vocalEstL * vocMix + instEstL * instMix;
            r = vocalEstR * vocMix + instEstR * instMix;
        }

        // Auto-Tune pitch correction (when enabled)
        const float monoForPitch = 0.5f * (l + r);
        pitchRingBuf[static_cast<size_t> (pitchWriteIdx)] = monoForPitch;
        pitchWriteIdx = (pitchWriteIdx + 1) % pitchBufSize;

        if (atPreset > 0 && atRetune > 0.01f)
        {
            if ((i & 63) == 0)
            {
                const float hz = estimatePitchHz();
                detectedPitchHz.store (hz);
                if (hz > 75.0f)
                {
                    const float targetHz = quantizeToScaleHz (hz, atKey, atScale);
                    const float desiredRatio = std::clamp (targetHz / hz, 0.75f, 1.33f);
                    const float strength = std::clamp (atRetune * (1.0f - atHuman * 0.5f), 0.05f, 0.95f);
                    const float targetRatio = 1.0f + (desiredRatio - 1.0f) * strength;
                    currentPitchRatio += (targetRatio - currentPitchRatio) * 0.15f;
                }
                else
                {
                    currentPitchRatio += (1.0f - currentPitchRatio) * 0.1f;
                }
            }

            pitchReadIdx += currentPitchRatio;
            while (pitchReadIdx >= static_cast<float> (pitchBufSize)) pitchReadIdx -= static_cast<float> (pitchBufSize);
            while (pitchReadIdx < 0.0f) pitchReadIdx += static_cast<float> (pitchBufSize);

            const int idx0 = static_cast<int> (pitchReadIdx);
            const int idx1 = (idx0 + 1) % pitchBufSize;
            const float frac = pitchReadIdx - static_cast<float> (idx0);
            const float shifted = pitchRingBuf[static_cast<size_t> (idx0)] * (1.0f - frac)
                                + pitchRingBuf[static_cast<size_t> (idx1)] * frac;

            const float tuneBlend = std::clamp (atRetune * 0.85f, 0.0f, 0.85f);
            l = l * (1.0f - tuneBlend) + shifted * tuneBlend;
            r = r * (1.0f - tuneBlend) + shifted * tuneBlend;
        }

        // 1) 3-Band EQ
        l = eqHighL.processSample (eqMidL.processSample (eqLowL.processSample (l))) * eqGain;
        r = eqHighR.processSample (eqMidR.processSample (eqLowR.processSample (r))) * eqGain;

        // 2) Compression
        preCompSum += std::abs (l) + std::abs (r);
        l = compressor.processSample (0, l);
        r = compressor.processSample (1, r);
        postCompSum += std::abs (l) + std::abs (r);

        // 3) Delay
        const float delOutL = delayL.popSample (0);
        const float delOutR = delayR.popSample (0);
        if (pingPong)
        {
            delayL.pushSample (0, l + delOutR * fb);
            delayR.pushSample (0, r + delOutL * fb);
        }
        else
        {
            delayL.pushSample (0, l + delOutL * fb);
            delayR.pushSample (0, r + delOutR * fb);
        }
        l = l * (1.0f - dMix * 0.35f) + delOutL * dMix;
        r = r * (1.0f - dMix * 0.35f) + delOutR * dMix;

        // 5) Stereo Imaging (Mid-Side width)
        const float m = 0.5f * (l + r);
        const float s = 0.5f * (l - r) * width;
        l = (m + s) * outGain;
        r = (m - s) * outGain;

        buffer.setSample (0, i, l);
        if (numChannels > 1)
            buffer.setSample (1, i, r);

        if ((i & 7) == 0)
        {
            const juce::SpinLock::ScopedLockType sl (telemetryLock);
            origWave[static_cast<size_t> (origWaveWriteIdx)] = std::clamp (rawMono, -1.0f, 1.0f);
            origWaveWriteIdx = (origWaveWriteIdx + 1) % 128;

            vectorPoints[static_cast<size_t> (vectorWriteIdx)] = { std::clamp (l, -1.0f, 1.0f), std::clamp (r, -1.0f, 1.0f) };
            vectorWriteIdx = (vectorWriteIdx + 1) % 128;
        }
    }

    // 4) Reverb (block processing)
    juce::dsp::AudioBlock<float> block (buffer);
    juce::dsp::ProcessContextReplacing<float> context (block);
    reverb.process (context);

    // Telemetry updates
    const float rms = std::sqrt (sumSq / static_cast<float> (numSamples) + 1e-10f);
    originalRmsDb.store (std::max (-60.0f, juce::Decibels::gainToDecibels (rms)));

    const float wRatio = std::sqrt (sideSq / (midSq + sideSq + 1e-8f));
    originalWidthEst.store (originalWidthEst.load() * 0.9f + wRatio * 0.1f);

    const float grRatio = (postCompSum + 1e-6f) / (preCompSum + 1e-6f);
    const float grDb = std::clamp (juce::Decibels::gainToDecibels (grRatio), -24.0f, 0.0f);
    gainReductionDb.store (gainReductionDb.load() * 0.8f + grDb * 0.2f);

    outputPeakL.store (buffer.getMagnitude (0, 0, numSamples));
    outputPeakR.store (numChannels > 1 ? buffer.getMagnitude (1, 0, numSamples) : outputPeakL.load());
}

bool AuraMasteringSamplerAudioProcessor::loadSampleFile (const juce::File& file)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (file));
    if (reader == nullptr)
        return false;

    const int maxSamples = static_cast<int> (std::min<juce::int64> (reader->lengthInSamples, static_cast<juce::int64> (reader->sampleRate * 60.0)));
    juce::AudioBuffer<float> tempBuf (static_cast<int> (std::min<unsigned int> (reader->numChannels, 2u)), maxSamples);
    reader->read (&tempBuf, 0, maxSamples, 0, true, true);

    {
        const juce::ScopedLock sl (sampleLock);
        sampleBuffer = std::move (tempBuf);
        loadedSampleName = file.getFileName();
        sampleReadPos.store (0);
        sampleLoaded.store (true);
    }

    analyzeSampleBuffer();
    return true;
}

void AuraMasteringSamplerAudioProcessor::analyzeSampleBuffer()
{
    const juce::ScopedLock sl (sampleLock);
    const int n = sampleBuffer.getNumSamples();
    const int ch = sampleBuffer.getNumChannels();
    if (n < fftSize)
        return;

    // Waveform preview (128 buckets)
    std::array<float, 128> preview {};
    const int step = std::max (1, n / 128);
    float sumSq = 0.0f, midSq = 0.0f, sideSq = 0.0f;

    for (int b = 0; b < 128; ++b)
    {
        float peak = 0.0f;
        const int start = b * step;
        const int end = std::min (n, start + step);
        for (int i = start; i < end; ++i)
        {
            const float l = sampleBuffer.getSample (0, i);
            const float r = (ch > 1) ? sampleBuffer.getSample (1, i) : l;
            const float m = 0.5f * (l + r);
            const float s = 0.5f * (l - r);
            peak = std::max (peak, std::abs (m));
            sumSq += m * m;
            midSq += m * m;
            sideSq += s * s;
        }
        preview[static_cast<size_t> (b)] = std::clamp (peak, 0.0f, 1.0f);
    }

    const float rms = std::sqrt (sumSq / static_cast<float> (n) + 1e-10f);
    sampleRmsDb.store (std::max (-60.0f, juce::Decibels::gainToDecibels (rms)));
    sampleWidthEst.store (std::sqrt (sideSq / (midSq + sideSq + 1e-8f)));

    // Average FFT spectrum across up to 16 evenly spaced frames
    std::array<float, numSpectrumBins> avgSpec {};
    avgSpec.fill (0.0f);
    const int numFrames = std::min (16, n / fftSize);
    std::array<float, fftSize * 2> localFft {};

    for (int f = 0; f < numFrames; ++f)
    {
        const int offset = (f * (n - fftSize)) / std::max (1, numFrames - 1);
        for (int i = 0; i < fftSize; ++i)
        {
            const float l = sampleBuffer.getSample (0, offset + i);
            const float r = (ch > 1) ? sampleBuffer.getSample (1, offset + i) : l;
            localFft[static_cast<size_t> (i)] = 0.5f * (l + r);
        }
        std::fill (localFft.begin() + fftSize, localFft.end(), 0.0f);
        window.multiplyWithWindowingTable (localFft.data(), fftSize);
        forwardFFT.performFrequencyOnlyForwardTransform (localFft.data());

        for (int b = 0; b < numSpectrumBins; ++b)
        {
            const float normPos = static_cast<float> (b) / static_cast<float> (numSpectrumBins - 1);
            const int binIdx = std::clamp (static_cast<int> (std::pow (normPos, 2.0f) * (fftSize / 2 - 1)), 1, fftSize / 2 - 1);
            const float mag = localFft[static_cast<size_t> (binIdx)] / static_cast<float> (fftSize * 0.25f);
            const float dbNorm = std::clamp ((juce::Decibels::gainToDecibels (mag + 1e-6f) + 60.0f) / 60.0f, 0.0f, 1.0f);
            avgSpec[static_cast<size_t> (b)] += dbNorm / static_cast<float> (numFrames);
        }
    }

    float lowE = 0.0f, midE = 0.0f, highE = 0.0f;
    for (int b = 0; b < numSpectrumBins; ++b)
    {
        if (b < 16)       lowE  += avgSpec[static_cast<size_t> (b)];
        else if (b < 42)  midE  += avgSpec[static_cast<size_t> (b)];
        else              highE += avgSpec[static_cast<size_t> (b)];
    }
    sampleLowEnergy  = lowE  / 16.0f;
    sampleMidEnergy  = midE  / 26.0f;
    sampleHighEnergy = highE / 22.0f;

    const juce::SpinLock::ScopedLockType tl (telemetryLock);
    sampleWavePreview = preview;
    sampleSpectrum = avgSpec;
}

void AuraMasteringSamplerAudioProcessor::setParamValue (const juce::String& paramId, float plainValue)
{
    if (auto* p = apvts.getParameter (paramId))
        p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
}

void AuraMasteringSamplerAudioProcessor::matchSampleToOriginal()
{
    if (!sampleLoaded.load())
        return;

    // Transfer tonal balance (EQ), dynamics target (Compression), and stereo width from Sample -> Original
    const float dLow  = std::clamp ((sampleLowEnergy  - origLowEnergy)  * 18.0f, -9.0f, 9.0f);
    const float dMid  = std::clamp ((sampleMidEnergy  - origMidEnergy)  * 18.0f, -9.0f, 9.0f);
    const float dHigh = std::clamp ((sampleHighEnergy - origHighEnergy) * 18.0f, -9.0f, 9.0f);

    setParamValue ("eqLow",  dLow);
    setParamValue ("eqMid",  dMid);
    setParamValue ("eqHigh", dHigh);

    const float rmsDiff = sampleRmsDb.load() - originalRmsDb.load();
    const float targetThresh = std::clamp (-16.0f - std::max (0.0f, rmsDiff) * 0.7f, -32.0f, -6.0f);
    setParamValue ("compThresh", targetThresh);
    setParamValue ("compRatio",  rmsDiff > 3.0f ? 4.5f : 2.8f);
    setParamValue ("eqGain",     std::clamp (rmsDiff * 0.45f, -6.0f, 6.0f));

    const float targetWidth = std::clamp (100.0f + (sampleWidthEst.load() - originalWidthEst.load()) * 140.0f, 50.0f, 175.0f);
    setParamValue ("stereoWidth", targetWidth);
}

void AuraMasteringSamplerAudioProcessor::applyEqPreset (int idx)
{
    switch (idx)
    {
        case 0: setParamValue ("eqLow",  0.0f); setParamValue ("eqMid",  0.0f); setParamValue ("eqHigh",  0.0f); break; // Flat
        case 1: setParamValue ("eqLow", -2.5f); setParamValue ("eqMid",  2.5f); setParamValue ("eqHigh",  3.5f); break; // Melody Vocal
        case 2: setParamValue ("eqLow", -7.0f); setParamValue ("eqMid",  1.0f); setParamValue ("eqHigh",  5.0f); break; // High-Pass Air
        case 3: setParamValue ("eqLow",  2.5f); setParamValue ("eqMid", -1.0f); setParamValue ("eqHigh",  4.0f); break; // Modern Pop
        case 4: setParamValue ("eqLow",  4.5f); setParamValue ("eqMid",  1.5f); setParamValue ("eqHigh", -1.5f); break; // Hip-Hop Warm
        case 5: setParamValue ("eqLow", -1.5f); setParamValue ("eqMid",  3.0f); setParamValue ("eqHigh",  2.5f); break; // Acoustic Clarity
        default: break;
    }
}

void AuraMasteringSamplerAudioProcessor::applyCompPreset (int idx)
{
    switch (idx)
    {
        case 0: setParamValue ("compThresh", -18.0f); setParamValue ("compRatio", 2.5f); setParamValue ("compAttack", 20.0f); setParamValue ("compRelease", 150.0f); break; // Smooth
        case 1: setParamValue ("compThresh", -22.0f); setParamValue ("compRatio", 4.0f); setParamValue ("compAttack",  8.0f); setParamValue ("compRelease",  90.0f); break; // Vocal Control
        case 2: setParamValue ("compThresh", -14.0f); setParamValue ("compRatio", 2.0f); setParamValue ("compAttack", 30.0f); setParamValue ("compRelease", 200.0f); break; // Master Glue
        case 3: setParamValue ("compThresh", -20.0f); setParamValue ("compRatio", 5.5f); setParamValue ("compAttack", 12.0f); setParamValue ("compRelease",  70.0f); break; // Punchy Beat
        case 4: setParamValue ("compThresh",  -8.0f); setParamValue ("compRatio", 10.0f);setParamValue ("compAttack",  2.0f); setParamValue ("compRelease",  60.0f); break; // Gentle Limit
        default: break;
    }
}

void AuraMasteringSamplerAudioProcessor::applyDelayPreset (int idx)
{
    switch (idx)
    {
        case 0: setParamValue ("delayTime", 280.0f); setParamValue ("delayFeedback", 0.30f); setParamValue ("delayMix", 0.16f); setParamValue ("delayPingPong", 0.0f); break; // Echo
        case 1: setParamValue ("delayTime",  95.0f); setParamValue ("delayFeedback", 0.14f); setParamValue ("delayMix", 0.22f); setParamValue ("delayPingPong", 0.0f); break; // Vocal Slapback
        case 2: setParamValue ("delayTime", 340.0f); setParamValue ("delayFeedback", 0.42f); setParamValue ("delayMix", 0.24f); setParamValue ("delayPingPong", 1.0f); break; // Ping-Pong Wide
        case 3: setParamValue ("delayTime", 420.0f); setParamValue ("delayFeedback", 0.48f); setParamValue ("delayMix", 0.20f); setParamValue ("delayPingPong", 0.0f); break; // Analog Tape
        case 4: setParamValue ("delayTime", 375.0f); setParamValue ("delayFeedback", 0.52f); setParamValue ("delayMix", 0.28f); setParamValue ("delayPingPong", 1.0f); break; // Ambient Dotted 1/8
        default: break;
    }
}

void AuraMasteringSamplerAudioProcessor::applyReverbPreset (int idx)
{
    switch (idx)
    {
        case 0: setParamValue ("revSize", 0.65f); setParamValue ("revDecay", 0.60f); setParamValue ("revDamping", 0.35f); setParamValue ("revMix", 0.22f); break; // Hall
        case 1: setParamValue ("revSize", 0.55f); setParamValue ("revDecay", 0.72f); setParamValue ("revDamping", 0.25f); setParamValue ("revMix", 0.28f); break; // Lush Vocal Plate
        case 2: setParamValue ("revSize", 0.32f); setParamValue ("revDecay", 0.35f); setParamValue ("revDamping", 0.55f); setParamValue ("revMix", 0.16f); break; // Warm Room
        case 3: setParamValue ("revSize", 0.90f); setParamValue ("revDecay", 0.88f); setParamValue ("revDamping", 0.30f); setParamValue ("revMix", 0.35f); break; // Cinema Space
        case 4: setParamValue ("revSize", 0.22f); setParamValue ("revDecay", 0.25f); setParamValue ("revDamping", 0.65f); setParamValue ("revMix", 0.10f); break; // Tight Studio
        default: break;
    }
}

void AuraMasteringSamplerAudioProcessor::applyStereoPreset (int idx)
{
    switch (idx)
    {
        case 0: setParamValue ("stereoWidth", 100.0f); break; // Natural
        case 1: setParamValue ("stereoWidth", 130.0f); break; // Wide
        case 2: setParamValue ("stereoWidth", 165.0f); break; // Ultra Wide
        case 3: setParamValue ("stereoWidth",  75.0f); break; // Focused Vocal
        case 4: setParamValue ("stereoWidth",   0.0f); break; // Mono Check
        default: break;
    }
}

void AuraMasteringSamplerAudioProcessor::applyAutoTunePreset (int idx)
{
    switch (idx)
    {
        case 0: setParamValue ("atRetune", 0.00f); setParamValue ("atHumanize", 1.00f); break; // Off
        case 1: setParamValue ("atRetune", 0.35f); setParamValue ("atHumanize", 0.65f); break; // Vocal Natural
        case 2: setParamValue ("atRetune", 0.25f); setParamValue ("atHumanize", 0.78f); break; // Melody Soft
        case 3: setParamValue ("atRetune", 0.65f); setParamValue ("atHumanize", 0.35f); break; // Modern Pop
        case 4: setParamValue ("atRetune", 0.95f); setParamValue ("atHumanize", 0.08f); break; // Hard Tune
        default: break;
    }
}

void AuraMasteringSamplerAudioProcessor::applyMasterPreset (int idx)
{
    switch (idx)
    {
        case 0: applyEqPreset (3); applyCompPreset (1); applyDelayPreset (0); applyReverbPreset (1); applyStereoPreset (1); applyAutoTunePreset (3); break; // Modern Pop
        case 1: applyEqPreset (1); applyCompPreset (0); applyDelayPreset (1); applyReverbPreset (1); applyStereoPreset (3); applyAutoTunePreset (2); break; // Telugu Melody Vocal
        case 2: applyEqPreset (5); applyCompPreset (2); applyDelayPreset (3); applyReverbPreset (2); applyStereoPreset (0); applyAutoTunePreset (1); break; // Acoustic Warmth
        case 3: applyEqPreset (4); applyCompPreset (3); applyDelayPreset (2); applyReverbPreset (4); applyStereoPreset (2); applyAutoTunePreset (0); break; // Club Punch
        case 4: applyEqPreset (0); applyCompPreset (0); applyDelayPreset (0); applyReverbPreset (4); applyStereoPreset (0); applyAutoTunePreset (0); break; // Clean Reset
        default: break;
    }
}

juce::String AuraMasteringSamplerAudioProcessor::getLoadedSampleName() const
{
    const juce::ScopedLock sl (sampleLock);
    return loadedSampleName;
}

void AuraMasteringSamplerAudioProcessor::getOriginalSpectrum (std::array<float, numSpectrumBins>& dest) const
{
    const juce::SpinLock::ScopedLockType sl (telemetryLock);
    dest = origSpectrum;
}

void AuraMasteringSamplerAudioProcessor::getSampleSpectrum (std::array<float, numSpectrumBins>& dest) const
{
    const juce::SpinLock::ScopedLockType sl (telemetryLock);
    dest = sampleSpectrum;
}

void AuraMasteringSamplerAudioProcessor::getOriginalWaveform (std::array<float, 128>& dest) const
{
    const juce::SpinLock::ScopedLockType sl (telemetryLock);
    dest = origWave;
}

void AuraMasteringSamplerAudioProcessor::getSampleWaveformPreview (std::array<float, 128>& dest) const
{
    const juce::SpinLock::ScopedLockType sl (telemetryLock);
    dest = sampleWavePreview;
}

void AuraMasteringSamplerAudioProcessor::getVectorscopePoints (std::array<juce::Point<float>, 128>& dest) const
{
    const juce::SpinLock::ScopedLockType sl (telemetryLock);
    dest = vectorPoints;
}

bool AuraMasteringSamplerAudioProcessor::hasEditor() const { return true; }

juce::AudioProcessorEditor* AuraMasteringSamplerAudioProcessor::createEditor()
{
    return new AuraMasteringSamplerAudioProcessorEditor (*this);
}

void AuraMasteringSamplerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void AuraMasteringSamplerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xmlState (getXmlFromBinary (data, sizeInBytes));
    if (xmlState != nullptr && xmlState->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xmlState));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new AuraMasteringSamplerAudioProcessor();
}
