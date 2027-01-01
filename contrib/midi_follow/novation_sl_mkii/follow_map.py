"""CC <-> parameter mapping of the Deluge's MIDI Follow mode."""

import xml.etree.ElementTree as ET

CC_UNMAPPED = 255

# MidiFollow::initDefaultMappings() in src/deluge/io/midi/midi_follow.cpp, using the names that
# paramNameForFile() in src/deluge/modulation/params/param.cpp writes to MIDIFollow.XML.
DEFAULT_PARAM_TO_CC = {
    "pitch": 3,
    "portamento": 5,
    "volumePostFX": 7,
    "pan": 10,
    "oscAPitch": 12,
    "oscBPitch": 13,
    "modulator1Pitch": 14,
    "modulator2Pitch": 15,
    "modFXRate": 16,
    "modFXFeedback": 17,
    "modFXOffset": 18,
    "waveFold": 19,
    "stutterRate": 20,
    "oscAVolume": 21,
    "oscAPhaseWidth": 23,
    "carrier1Feedback": 24,
    "oscBVolume": 26,
    "compressorThreshold": 27,
    "oscBPhaseWidth": 28,
    "carrier2Feedback": 29,
    "oscAWavetablePosition": 30,  # the firmware maps CC 25 to it as well, feedback uses 30
    "reverseProbability": 36,
    "spreadVelocity": 37,
    "spreadOctave": 39,
    "spreadGate": 40,
    "noiseVolume": 41,
    "rhythm": 42,
    "sequenceLength": 43,
    "chordPolyphony": 44,
    "ratchetAmount": 45,
    "noteProbability": 46,
    "bassProbability": 47,
    "chordProbability": 48,
    "ratchetProbability": 49,
    "arpGate": 50,
    "arpRate": 51,
    "delayFeedback": 52,
    "delayRate": 53,
    "modulator1Volume": 54,
    "modulator1Feedback": 55,
    "modulator2Volume": 56,
    "modulator2Feedback": 57,
    "lfo1Rate": 58,
    "lfo2Rate": 59,
    "compressorShape": 60,
    "sidechainCompressorVolume": 61,
    "bitcrushAmount": 62,
    "sampleRateReduction": 63,
    "lpfMorph": 70,
    "lpfResonance": 71,
    "env1Release": 72,
    "env1Attack": 73,
    "lpfFrequency": 74,
    "env1Decay": 75,
    "env1Sustain": 76,
    "env2Attack": 77,
    "env2Decay": 78,
    "env2Sustain": 79,
    "env2Release": 80,
    "hpfFrequency": 81,
    "hpfResonance": 82,
    "hpfMorph": 83,
    "bassFreq": 84,
    "trebleFreq": 85,
    "bass": 86,
    "treble": 87,
    "reverbAmount": 91,
    "modFXDepth": 93,
    "env3Attack": 102,
    "env3Decay": 103,
    "env3Sustain": 104,
    "env3Release": 105,
    "env4Attack": 106,
    "env4Decay": 107,
    "env4Sustain": 108,
    "env4Release": 109,
    "lfo3Rate": 110,
    "lfo4Rate": 111,
    "swapProbability": 112,
    "glideProbability": 113,
}

# At most 8 characters, so that a name still fits a narrow LCD field with a gap after it.
# Names that are missing here are simply cut off.
SHORT_NAMES = {
    "lpfFrequency": "LPF Freq",
    "lpfResonance": "LPF Res",
    "lpfMorph": "LPF Mrph",
    "hpfFrequency": "HPF Freq",
    "hpfResonance": "HPF Res",
    "hpfMorph": "HPF Mrph",
    "delayRate": "Dly Rate",
    "delayFeedback": "Dly Fdbk",
    "reverbAmount": "Reverb",
    "modFXRate": "FX Rate",
    "modFXDepth": "FX Depth",
    "modFXFeedback": "FX Fdbk",
    "modFXOffset": "FX Offs",
    "volumePostFX": "Volume",
    "pan": "Pan",
    "pitch": "Pitch",
    "portamento": "Porta",
    "waveFold": "WaveFold",
    "stutterRate": "Stutter",
    "noiseVolume": "Noise",
    "oscAVolume": "OscA Vol",
    "oscBVolume": "OscB Vol",
    "oscAPitch": "OscA Pch",
    "oscBPitch": "OscB Pch",
    "oscAPhaseWidth": "OscA PW",
    "oscBPhaseWidth": "OscB PW",
    "oscAWavetablePosition": "OscA Wav",
    "oscBWavetablePosition": "OscB Wav",
    "modulator1Volume": "Mod1 Vol",
    "modulator2Volume": "Mod2 Vol",
    "modulator1Pitch": "Mod1 Pch",
    "modulator2Pitch": "Mod2 Pch",
    "modulator1Feedback": "Mod1 Fbk",
    "modulator2Feedback": "Mod2 Fbk",
    "carrier1Feedback": "Car1 Fbk",
    "carrier2Feedback": "Car2 Fbk",
    "bassFreq": "BassFreq",
    "trebleFreq": "TrebFreq",
    "bass": "Bass",
    "treble": "Treble",
    "bitcrushAmount": "Bitcrush",
    "sampleRateReduction": "Decimate",
    "compressorThreshold": "CompThrs",
    "compressorShape": "SC Shape",
    "sidechainCompressorVolume": "SC Vol",
    "arpRate": "Arp Rate",
    "arpGate": "Arp Gate",
    **{f"lfo{n}Rate": f"LFO{n} Rt" for n in range(1, 5)},
    **{
        f"env{n}{stage}": f"Env{n} {short}"
        for n in range(1, 5)
        for stage, short in (
            ("Attack", "Atk"),
            ("Decay", "Dec"),
            ("Sustain", "Sus"),
            ("Release", "Rel"),
        )
    },
}


def short_name(param):
    return SHORT_NAMES.get(param, param[:8])


def load_param_to_cc(path=None):
    """Read SETTINGS/MIDIFollow.XML, or return the firmware defaults if no path is given."""
    if path is None:
        return dict(DEFAULT_PARAM_TO_CC)

    mappings = ET.parse(path).getroot()
    if mappings.tag != "defaultCCMappings":
        mappings = mappings.find("defaultCCMappings")
    if mappings is None:
        raise ValueError(f"{path}: no <defaultCCMappings> found")

    result = {}
    for element in mappings:
        cc = int((element.text or "").strip())
        if cc == CC_UNMAPPED:
            continue
        if not 0 <= cc <= 127:
            raise ValueError(f"{path}: <{element.tag}> has invalid CC {cc}")
        result[element.tag] = cc
    return result
