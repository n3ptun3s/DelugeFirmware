/*
 * Copyright © 2014-2023 Synthstrom Audible Limited
 *
 * This file is part of The Synthstrom Audible Deluge Firmware.
 *
 * The Synthstrom Audible Deluge Firmware is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software Foundation,
 * either version 3 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with this program.
 * If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include "definitions_cxx.hpp"
#include "gui/colour/colour.h"
#include "gui/views/audio_clip_view.h"
#include "gui/waveform/waveform_render_data.h"
#include "io/midi/learned_midi.h"
#include "model/clip/clip.h"
#include "model/sample/sample_controls.h"
#include "model/sample/sample_holder_for_clip.h"
#include "model/sample/sample_playback_guide.h"
#include "model/time_signature.h"
#include "model/timeline_counter.h"
#include "modulation/params/param.h"
#include "util/containers.h"
#include "util/d_string.h"
#include <cstdint>

class Song;
class ParamManagerForTimeline;
class Output;
class AudioClip;
class InstrumentClip;
class Action;
namespace deluge::gui {
class TimelineView;
} // namespace deluge::gui
using deluge::gui::TimelineView;
class ParamManagerForTimeline;
class ModelStackWithTimelineCounter;
class Serializer;
class Deserializer;

enum class ScrubEventKind : uint8_t { CUT, LOOP, RESET, REVERSE, OCTAVE, TRANSPOSE };

/// A recorded cut. Stored on song ticks rather than Clip positions, because a cut moves the Clip's position.
struct ScrubEvent {
	int32_t tick; // Ticks since the start of the sequence
	int32_t a;    // Position to jump to, which is also the loop start. For OCTAVE and TRANSPOSE, the octave or semitone
	int32_t b;    // Loop end
	uint8_t slot;
	ScrubEventKind kind;
	uint8_t reversed;
};

class Clip : public TimelineCounter {

public:
	Clip(ClipType newType);
	~Clip() override;
	bool cancelAnyArming();
	int32_t getMaxZoom();
	virtual int32_t getMaxLength();
	virtual Error clone(ModelStackWithTimelineCounter* modelStack, bool shouldFlattenReversing = false) const = 0;
	void cloneFrom(Clip const* other);
	void beginInstance(Song* song, int32_t arrangementRecordPos);
	void endInstance(int32_t arrangementRecordPos, bool evenIfOtherClip = false);
	virtual void setPos(ModelStackWithTimelineCounter* modelStack, int32_t newPos,
	                    bool useActualPosForParamManagers = true);
	virtual void setPosForParamManagers(ModelStackWithTimelineCounter* modelStack, bool useActualPos = true);
	virtual void expectNoFurtherTicks(Song* song, bool actuallySoundChange = true) = 0;
	virtual void resumePlayback(ModelStackWithTimelineCounter* modelStack, bool mayMakeSound = true) = 0;
	virtual void reGetParameterAutomation(ModelStackWithTimelineCounter* modelStack);
	virtual void processCurrentPos(ModelStackWithTimelineCounter* modelStack, uint32_t ticksSinceLast);
	void prepareForDestruction(ModelStackWithTimelineCounter* modelStack,
	                           InstrumentRemoval instrumentRemovalInstruction);
	uint32_t getActualCurrentPosAsIfPlayingInForwardDirection();
	int32_t getCurrentPosAsIfPlayingInForwardDirection();
	Clip* getClipBeingRecordedFrom();
	Clip* getClipToRecordTo();
	[[nodiscard]] bool isArrangementOnlyClip() const;
	bool isActiveOnOutput();
	virtual bool deleteSoundsWhichWontSound(Song* song);
	virtual Error appendClip(ModelStackWithTimelineCounter* thisModelStack,
	                         ModelStackWithTimelineCounter* otherModelStack);
	Error resumeOriginalClipFromThisClone(ModelStackWithTimelineCounter* modelStackOriginal,
	                                      ModelStackWithTimelineCounter* modelStackClone);
	virtual Error transferVoicesToOriginalClipFromThisClone(ModelStackWithTimelineCounter* modelStackOriginal,
	                                                        ModelStackWithTimelineCounter* modelStackClone) {
		return Error::NONE;
	}
	virtual void increaseLengthWithRepeats(ModelStackWithTimelineCounter* modelStack, int32_t newLength,
	                                       IndependentNoteRowLengthIncrease independentNoteRowInstruction,
	                                       bool completelyRenderOutIterationDependence = false,
	                                       Action* action = nullptr) {
	} // This is not implemented for AudioClips - because in the cases where we call this, we don't want it to happen
	  // for AudioClips
	virtual void lengthChanged(ModelStackWithTimelineCounter* modelStack, int32_t oldLength, Action* action = nullptr);
	virtual void getSuggestedParamManager(Clip* newClip, ParamManagerForTimeline** suggestedParamManager, Sound* sound);
	virtual ParamManagerForTimeline* getCurrentParamManager() { return nullptr; }

	// You're likely to want to call pickAnActiveClipIfPossible() after this
	virtual void detachFromOutput(ModelStackWithTimelineCounter* modelStack, bool shouldRememberDrumName,
	                              bool shouldDeleteEmptyNoteRowsAtEndOfList = false,
	                              bool shouldRetainLinksToSounds = false, bool keepNoteRowsWithMIDIInput = true,
	                              bool shouldGrabMidiCommands = false, bool shouldBackUpExpressionParamsToo = true) = 0;

	virtual Error undoDetachmentFromOutput(ModelStackWithTimelineCounter* modelStack);
	virtual bool renderAsSingleRow(ModelStackWithTimelineCounter* modelStack, TimelineView* editorScreen,
	                               int32_t xScroll, uint32_t xZoom, RGB* image, uint8_t occupancyMask[],
	                               bool addUndefinedArea = true, int32_t noteRowIndexStart = 0,
	                               int32_t noteRowIndexEnd = 2147483647, int32_t xStart = 0,
	                               int32_t xEnd = kDisplayWidth, bool allowBlur = true, bool drawRepeats = false);

	// To be called after Song loaded, to link to the relevant Output object
	virtual Error claimOutput(ModelStackWithTimelineCounter* modelStack) = 0;
	virtual void finishLinearRecording(ModelStackWithTimelineCounter* modelStack, Clip* nextPendingLoop = nullptr,
	                                   int32_t buttonLatencyForTempolessRecord = 0) = 0;
	virtual Error beginLinearRecording(ModelStackWithTimelineCounter* modelStack, int32_t buttonPressLatency) = 0;
	void drawUndefinedArea(int32_t localScroll, uint32_t, int32_t lengthToDisplay, RGB* image, uint8_t[],
	                       int32_t imageWidth, TimelineView* editorScreen, bool tripletsOnHere);
	bool opportunityToBeginSessionLinearRecording(ModelStackWithTimelineCounter* modelStack, bool* newOutputCreated,
	                                              int32_t buttonPressLatency);
	virtual Clip* cloneAsNewOverdub(ModelStackWithTimelineCounter* modelStack, OverDubType newOverdubNature) = 0;

	/// returns whether the clip needs to be cloned for overdubs (old style) or will actually overdub its audio like a
	/// normal looper
	virtual bool shouldCloneForOverdubs() {
		return true; // instrument version of in place overdub doesn't quite work so never do it for now
	};
	void setupOverdubInPlace(OverDubType type);
	virtual bool getCurrentlyRecordingLinearly() = 0;
	virtual bool currentlyScrollableAndZoomable() = 0;
	virtual void clear(Action* action, ModelStackWithTimelineCounter* modelStack, bool clearAutomation,
	                   bool clearSequenceAndMPE);

	void writeToFile(Serializer& writer, Song* song);
	virtual void writeDataToFile(Serializer& writer, Song* song);
	void writeMidiCommandsToFile(Serializer& writer, Song* song);
	virtual char const* getXMLTag() = 0;
	virtual Error readFromFile(Deserializer& reader, Song* song) = 0;
	void readTagFromFile(Deserializer& reader, char const* tagName, Song* song, int32_t* readAutomationUpToPos);

	virtual void copyBasicsFrom(Clip const* otherClip);
	void setupForRecordingAsAutoOverdub(Clip* existingClip, Song* song, OverDubType newOverdubNature);
	void outputChanged(ModelStackWithTimelineCounter* modelStack, Output* newOutput);
	virtual bool isAbandonedOverdub() = 0;
	virtual bool wantsToBeginLinearRecording(Song* song);
	virtual void quantizeLengthForArrangementRecording(ModelStackWithTimelineCounter* modelStack, int32_t lengthSoFar,
	                                                   uint32_t timeRemainder, int32_t suggestedLength,
	                                                   int32_t alternativeLongerLength) = 0;
	virtual void abortRecording() = 0;
	virtual void stopAllNotesPlaying(Song* song, bool actuallySoundChange = true) {}
	virtual bool willCloneOutputForOverdub() { return false; }
	void setSequenceDirectionMode(ModelStackWithTimelineCounter* modelStack, SequenceDirection newSequenceDirection);
	virtual void incrementPos(ModelStackWithTimelineCounter* modelStack, int32_t numTicks);
	/// Return true if successfully shifted
	virtual bool shiftHorizontally(ModelStackWithTimelineCounter* modelStack, int32_t amount, bool shiftAutomation,
	                               bool shiftSequenceAndMPE) = 0;

	// ----- TimelineCounter implementation -------
	[[nodiscard]] uint32_t getLivePos() const override;
	[[nodiscard]] int32_t getLoopLength() const override;
	[[nodiscard]] bool isPlayingAutomationNow() const override;
	[[nodiscard]] bool backtrackingCouldLoopBackToEnd() const override;
	[[nodiscard]] int32_t getPosAtWhichPlaybackWillCut(ModelStackWithTimelineCounter const* modelStack) const override;
	[[nodiscard]] int32_t getLastProcessedPos() const override;
	bool possiblyCloneForArrangementRecording(ModelStackWithTimelineCounter* modelStack) override;
	TimelineCounter* getTimelineCounterToRecordTo() override;
	void getActiveModControllable(ModelStackWithTimelineCounter* modelStack) override;
	void expectEvent() override;

	/// Runtime-only playhead control for scrubbing (scrub view and shift + pad in song view): jump to a position at a
	/// given swung tick, and keep the playhead inside a sub-range of the Clip. Not saved with the song.
	struct Scrub {
		int64_t jumpAtTick = -1; // Swung tick to jump at, -1 = none pending
		int32_t jumpToPos = 0;
		int32_t loopStart = -1; // Clip positions, -1 = no sub-loop
		int32_t loopEnd = -1;
		int64_t eventsDoneTo = -1;   // Swung tick up to which recorded events have been looked at, -1 = none yet
		int32_t randomStep = -1;     // Step the playhead was last in when rolling for a random jump
		int32_t pendingLoopEnd = -1; // End the sub-loop takes on next time it comes round, -1 = none
		bool repeatHeld = false;     // Beat repeat is holding the sub-loop. Recorded sequences wait while it does
		bool randomHeld = false;     // Every step jumps, for as long as random all is held
		// Every step jumps too, but to where the song's own step says, so that all the Clips land together
		bool shuffleHeld = false;
		bool pitchOn = false; // A random pitch is sounding, and pitchBase is what to go back to
		int8_t pitchBase = 0;
		int8_t rollPitch = 0; // This step's random pitch: semitones, or with rollInKey degrees of the scale
		bool rollInKey = false;
		bool revOn = false;     // Random has turned the sample round for this step
		int64_t stepUntil = -1; // Swung tick at which a retriggered or reversed step is over, -1 = none
		int32_t stepNext = 0;   // Clip position to carry on from then, as if the step had played through
		int32_t stepLength = 0;
		int32_t retrigStart = 0;  // Clip position the repeats go back to
		int32_t retrigLength = 0; // Ticks between repeats, 0 = none
		int64_t lockStart = -1;   // Step of the song the locked window of rolls starts at, -1 = rolling
		int32_t lockLength = 0;   // In steps
		int32_t lockStepLength = 0;
	} scrub;
	/// At each step of the scrub loop, or the whole Clip, roll for a jump to a random step, for repeating the step's
	/// start and for a random pitch. Unlike scrub, survives a stop.
	bool scrubRandomOn = false;
	uint8_t scrubRandomChance = 100; // Percent chance per step of a jump
	uint8_t scrubRetrigChance = 0;
	uint8_t scrubPitchChance = 0;
	uint8_t scrubRandomStep = 0; // 0 = Clip / 16, 1 = 1/16, 2 = 1/8, 3 = 1/4
	uint8_t scrubRetrigRate = 1; // 0 = 1/16, 1 = 1/32, 2 = 1/64, 3 = one of those at random
	uint8_t scrubPitchRange = 1; // 0 = up to 2 semitones either way, 1 = 7, 2 = 12, 3 = an octave up or down
	uint8_t scrubRevChance = 0;  // Audio only: the step plays backwards
	uint8_t scrubRetrigRamp = 0; // 0 = off, 1 = up, 2 = down, an octave over the repeats of a step
	bool scrubPitchInKey = false;
	uint8_t scrubLockBars = 0; // 0 = 1 bar, 1 = 2, 2 = 4
	/// In the scrub view's drop lane, which beat repeat, auto and random all keep to. Kept apart from scrub, which a
	/// resync clears, and not saved.
	bool scrubInDrop = false;
	static constexpr int32_t kNumRandomSteps = 4;
	static constexpr int32_t kNumRetrigRates = 4;
	static constexpr int32_t kNumPitchRanges = 4;
	static constexpr int32_t kNumRetrigRamps = 3;
	static constexpr int32_t kNumLockLengths = 3;
	/// What random did at a step, kept so a stretch of it can be locked and played again
	struct ScrubRoll {
		int8_t step = -1;   // The one played, -1 = nothing kept
		uint8_t retrig = 0; // Rate + 1, 0 = none
		int8_t pitch = 0;
		uint8_t flags = 0;
	};
	static constexpr uint8_t kRollReversed = 1;
	static constexpr uint8_t kRollInKey = 2;
	static constexpr int32_t kNumScrubRolls = 128; // Twice the longest lock, which the rolls since can't reach
	static constexpr int32_t kMaxLockLength = 64;
	deluge::vector<ScrubRoll> scrubRolls; // By step of the song, made on the first roll
	/// Plays the last whole 1, 2 or 4 bars of rolls again and again, or goes back to rolling. Returns whether locked
	bool scrubToggleLock();
	[[nodiscard]] bool scrubLocked() const { return scrub.lockStart >= 0; }
	/// Armed or recording as a resample to loop: records with no need for the record button, and ends by soloing.
	bool scrubResampling = false;
	/// Shift on the resample pad: when the loop takes over, every other playing Clip is armed to stop rather than
	/// the new one soloing, so the tracks really end instead of playing on underneath.
	bool scrubStopOthers = false;
	/// Level the Clip had before a MIDI cut set one from its velocity, so a resync can put it back. The sentinel
	/// means untouched - a real param value of it is not worth guarding against.
	/// Song tick where a resampled loop's position 0 fell, modulo its length. Its place on the song's grid is off by
	/// this, as it rarely starts on a multiple of its length. Runtime only, song ticks restart along with the Clip.
	int32_t scrubGridOffset = 0;
	[[nodiscard]] int32_t scrubGridPos(int64_t tick) const {
		return static_cast<int32_t>(((tick - scrubGridOffset) % loopLength + loopLength) % loopLength);
	}
	static constexpr int32_t kMaxScrubEvents = 512;
	deluge::vector<ScrubEvent> scrubEvents;
	/// Schedule a jump of the playhead. A tick in the past jumps on the next tick, ahead by how late it is.
	void scrubJump(int32_t pos, int64_t atTick);
	void setScrubLoop(int32_t start, int32_t end);
	/// Also takes back a random pitch
	void clearScrub();
	/// Puts back the pitch from before random pitch took over, if it has
	void scrubEndRandomPitch();
	/// Ends a retriggered or reversed step. keepSound turns the sample round where it is, otherwise the caller moves
	/// the playhead
	void scrubEndRandomStep(bool keepSound);
	/// Transpose as set by hand or a sequence, which ends a random pitch
	void scrubSetPitch(int32_t semitones);
	/// Transpose that isn't random right now
	[[nodiscard]] int32_t scrubPitch() const { return scrub.pitchOn ? scrub.pitchBase : scrubGetTranspose(); }
	/// Length of a step for random, in ticks
	[[nodiscard]] int32_t scrubRandomStepLength() const;
	/// Whether scrubbing may move the playhead right now. Positions assume the Clip runs forwards.
	virtual bool scrubAllowed() { return !getCurrentlyRecordingLinearly() && !currentlyPlayingReversed; }

	Output* output;

	// Song::renderAudio() reads these three for every Output, every render: keep them together, in one cache line
	Clip* beingRecordedFromClip;
	bool soloingInSessionMode;
	bool activeIfNoSolo;

	int16_t colourOffset;

	const ClipType type;
	uint8_t section;
	/// This clip's own time signature, which it has instead of its section's. Kept by clones and by a clip copied
	/// into the arrangement, which has no section.
	std::optional<TimeSignature> timeSignatureOverride;
	/// The time signature the grid lays this clip out by: its own, else its section's if the section has one, else the
	/// song's.
	[[nodiscard]] const TimeSignature& getEffectiveTimeSignature(const Song& song) const;
	/// Takes the clip out of its section, as a clip only in the arrangement is, keeping the time signature it had.
	void detachFromSection(Song& song);
	ArmState armState;
	bool activeIfNoSoloBeforeStemExport; // Used by stem export to restore previous state
	bool exportStem;                     // Used by stem export to flag if this note row should be exported
	bool wasActiveBefore;                // A temporary thing used by Song::doLaunch()
	bool gotInstanceYet;                 // For use only while loading song

	bool isPendingOverdub;
	bool isUnfinishedAutoOverdub;
	bool wasWantingToDoLinearRecordingBeforeCountIn; // Only valid during a count-in
	OverDubType overdubNature;

	LearnedMIDI muteMIDICommand;

	int32_t loopLength;

	// Before linear recording of this Clip began, and this Clip started getting extended to multiples of this
	int32_t originalLength;

	int32_t lastProcessedPos;

	int32_t repeatCount;

	uint32_t indexForSaving; // For use only while saving song

	// indexForSaving of an arrangement-only Clip with no ClipInstance, which isn't written, so takes no index
	static constexpr uint32_t kNotSaved = 0x7FFFFFFF;

	LaunchStyle launchStyle;
	int64_t fillEventAtTickCount;
	bool overdubsShouldCloneOutput;

	// START ~ new Automation Clip View Variables
	bool onAutomationClipView; // new to save the view that you are currently in
	                           //(e.g. if you leave clip and want to come back where you left off)

	/// last selected Parameter to be edited in Automation Instrument Clip View
	int32_t lastSelectedParamID;
	deluge::modulation::params::Kind lastSelectedParamKind;
	int32_t lastSelectedParamShortcutX;
	int32_t lastSelectedParamShortcutY;
	int32_t lastSelectedParamArrayPosition;
	OutputType lastSelectedOutputType;
	PatchSource lastSelectedPatchSource;
	// END ~ new Automation Clip View Variables

	/// Forgets the parameter last chosen in the automation editor, so the clip's automation view opens on its overview.
	void clearAutomationSelection();

	virtual bool isEmpty(bool displayPopup = true) = 0;

	virtual bool renderSidebar(uint32_t whichRows = 0, RGB image[][kDisplayWidth + kSideBarWidth] = nullptr,
	                           uint8_t occupancyMask[][kDisplayWidth + kSideBarWidth] = nullptr) = 0;
	// Setup the name per clip on session/song/grid view and to be selectable on the arranger
	String name;

protected:
	/// Moves the playhead for a pending scrub jump or sub-loop. Returns true if it moved.
	bool processScrub(ModelStackWithTimelineCounter* modelStack);
	/// Act on recorded events that have come round, and make sure we get a tick for the next one
	void processScrubEvents(int64_t now);
	virtual void scrubSetDirection(bool reversed) {}

	virtual void scrubSetTranspose(int32_t semitones) {}
	[[nodiscard]] virtual int32_t scrubGetTranspose() const { return 0; }
	/// Moves each note by degrees of the song's scale, where scrubPitchesInKey
	virtual void scrubSetScaleSteps(int32_t steps) {}
	[[nodiscard]] virtual bool scrubPitchesInKey() const { return false; }
	/// Audio clips not already reversed by hand
	[[nodiscard]] virtual bool scrubMayReverse() const { return false; }
	/// Turns the sample round with no seek, as the caller moves the playhead
	virtual void scrubFlip(bool reversed) {}
	void applyScrubEvent(ScrubEvent const& event, int64_t tick);
	/// Rolls the dice once each step, from position pos, or plays back a locked roll. Returns a position to jump to, or
	/// -1 to stay
	int32_t scrubRandomRoll(int32_t pos, int64_t now);
	[[nodiscard]] ScrubRoll scrubRollDice(int32_t playedStep);
	[[nodiscard]] int32_t scrubRandomPitchValue(bool& inKey);
	/// Base pitch plus this step's random pitch plus ramp
	void scrubApplyPitch(int32_t ramp);
	/// While a step is being retriggered: where to jump back to, or -1. Ends it once the step is over
	int32_t scrubRetrigPos(int64_t now);
	void limitWaitToScrubRandomStep();
	/// Put the playhead at pos and carry on playing from there
	virtual void scrubMoveTo(ModelStackWithTimelineCounter* modelStack, int32_t pos) = 0;
	virtual void posReachedEnd(ModelStackWithTimelineCounter* modelStack); // May change the TimelineCounter in the
	                                                                       // modelStack if new Clip got created
	virtual bool
	cloneOutput(ModelStackWithTimelineCounter* modelStack) = 0; // Returns whether a new Output was in fact created
	Error solicitParamManager(Song* song, ParamManager* newParamManager = nullptr,
	                          Clip* favourClipForCloningParamManager = nullptr);
	virtual void pingpongOccurred(ModelStackWithTimelineCounter* modelStack) {}
};
