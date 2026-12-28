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

#include "model/clip/clip.h"
#include "definitions_cxx.hpp"
#include "gui/ui/root_ui.h"
#include "gui/ui/ui.h"
#include "gui/views/automation_view.h"
#include "gui/views/view.h"
#include "io/debug/log.h"
#include "io/midi/midi_follow.h"
#include "memory/general_memory_allocator.h"
#include "model/action/action_logger.h"
#include "model/clip/audio_clip.h"
#include "model/clip/clip_instance.h"
#include "model/clip/scrub_pitch.h"
#include "model/consequence/consequence_clip_begin_linear_record.h"
#include "model/consequence/consequence_output_existence.h"
#include "model/output.h"
#include "model/song/song.h"
#include "playback/mode/playback_mode.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "processing/sound/sound_instrument.h"
#include "storage/storage_manager.h"
#include "util/exceptions.h"
#include <algorithm>
#include <climits>
#include <cstring>
#include <new>

namespace params = deluge::modulation::params;

uint32_t loopRecordingCandidateRecentnessNextValue = 1;

Clip::Clip(ClipType newType) : type(newType) {
	soloingInSessionMode = false;
	armState = ArmState::OFF;
	activeIfNoSolo = true;
	activeIfNoSoloBeforeStemExport = activeIfNoSolo;
	exportStem = false;
	wasActiveBefore = false; // Want to set this default in case a Clip was created during playback

	section = 0;
	output = nullptr;
	beingRecordedFromClip = nullptr;
	isPendingOverdub = false;
	isUnfinishedAutoOverdub = false;
	colourOffset = -60;
	overdubNature = OverDubType::Normal;
	originalLength = 0;
	armedForRecording = true;
	launchStyle = LaunchStyle::DEFAULT;
	fillEventAtTickCount = 0;

	// initialize automation clip view variables
	onAutomationClipView = false;
	lastSelectedOutputType = OutputType::NONE;
	clearAutomationSelection();
	// end initialize of automation clip view variables

	sequenceDirectionMode = SequenceDirection::FORWARD;
}

void Clip::clearAutomationSelection() {
	lastSelectedParamID = params::kNoParamID;
	lastSelectedParamKind = params::Kind::NONE;
	lastSelectedParamShortcutX = kNoSelection;
	lastSelectedParamShortcutY = kNoSelection;
	lastSelectedPatchSource = PatchSource::NONE;
	lastSelectedParamArrayPosition = 0;
}

Clip::~Clip() {
	// MIDI follow remembers which clip each held note went to, so it can send the note-off there. Clips are freed
	// from several places (Song::deleteClipObject(), the undo log, failed creation), so forget the clip here.
	midiFollow.removeClip(this);

	// currentSong is null while the old song is being torn down in deleteOldSongBeforeLoadingNew() (it's nulled before
	// the delete), so guard against it - getCurrentClip() dereferences currentSong.
	if (currentSong && getCurrentClip() == this) {
		currentSong->setCurrentClip(nullptr);
	}
}

// This is more exhaustive than copyBasicsFrom(), and is designed to be used *between* different Clip types, just for
// the things which Clips have in common
void Clip::cloneFrom(Clip const* otherClip) {
	Clip::copyBasicsFrom(otherClip);
	soloingInSessionMode = otherClip->soloingInSessionMode;
	armState = otherClip->armState;
	activeIfNoSolo = otherClip->activeIfNoSolo;
	wasActiveBefore = otherClip->wasActiveBefore;
	muteMIDICommand = otherClip->muteMIDICommand;
	lastProcessedPos = otherClip->lastProcessedPos;
	repeatCount = otherClip->repeatCount;
	armedForRecording = otherClip->armedForRecording;
	launchStyle = otherClip->launchStyle;
}

void Clip::copyBasicsFrom(Clip const* otherClip) {
	loopLength = otherClip->loopLength;
	colourOffset = otherClip->colourOffset;
	// modKnobMode = otherClip->modKnobMode;
	section = otherClip->section;
	launchStyle = otherClip->launchStyle;
	onAutomationClipView = otherClip->onAutomationClipView;
	timeSignatureOverride = otherClip->timeSignatureOverride;
}

const TimeSignature& Clip::getEffectiveTimeSignature(const Song& song) const {
	if (timeSignatureOverride.has_value()) {
		return *timeSignatureOverride;
	}
	if (section < kMaxNumSections && song.sections[section].timeSignature.has_value()) {
		return *song.sections[section].timeSignature;
	}
	return song.timeSignature;
}

void Clip::detachFromSection(Song& song) {
	if (!timeSignatureOverride.has_value()) {
		const TimeSignature& signature = getEffectiveTimeSignature(song);
		// Outside a section it would follow the song's
		if (signature != song.timeSignature) {
			timeSignatureOverride = signature;
		}
	}
	section = 255;
}

void Clip::setupForRecordingAsAutoOverdub(Clip* existingClip, Song* song, OverDubType newOverdubNature) {
	copyBasicsFrom(existingClip);

	uint32_t newLength = existingClip->loopLength;

	if (newOverdubNature != OverDubType::ContinuousLayering) {
		uint32_t currentScreenLength = currentSong->xZoom[NAVIGATION_CLIP] << kDisplayWidthMagnitude;

		// If new length is a multiple of screen length, just use screen length
		if ((newLength % currentScreenLength) == 0) {
			newLength = currentScreenLength;
		}
	}

	loopLength = originalLength = newLength;

	soloingInSessionMode = existingClip->soloingInSessionMode;
	armState = ArmState::ON_NORMAL;
	activeIfNoSolo = false;
	wasActiveBefore = false;
	isPendingOverdub = true;
	isUnfinishedAutoOverdub = true;
}

bool Clip::cancelAnyArming() {
	if (armState != ArmState::OFF) {
		armState = ArmState::OFF;
		return true;
	}
	return false;
}

int32_t Clip::getMaxZoom() {
	int32_t maxLength = getMaxLength();
	uint32_t thisLength = kDisplayWidth * 3;
	while (thisLength < maxLength) {
		thisLength <<= 1;
	}
	return thisLength >> kDisplayWidthMagnitude;
}

uint32_t Clip::getLivePos() const {
	int32_t currentPosHere = lastProcessedPos;

	int32_t numSwungTicksInSinceLastActioned = playbackHandler.getNumSwungTicksInSinceLastActionedSwungTick();

	if (currentlyPlayingReversed) {
		numSwungTicksInSinceLastActioned = -numSwungTicksInSinceLastActioned;
	}

	int32_t livePos = currentPosHere + numSwungTicksInSinceLastActioned;
	if (livePos < 0) {
		livePos += loopLength; // Could happen if reversing and currentPosHere is 0.
	}

	return livePos;
}

uint32_t Clip::getActualCurrentPosAsIfPlayingInForwardDirection() {
	int32_t actualPos = lastProcessedPos;

	int32_t numSwungTicksInSinceLastActioned = playbackHandler.getNumSwungTicksInSinceLastActionedSwungTick();

	if (currentlyPlayingReversed) {
		actualPos = loopLength - actualPos;
	}

	actualPos += numSwungTicksInSinceLastActioned;

	return actualPos;
}

int32_t Clip::getCurrentPosAsIfPlayingInForwardDirection() {
	int32_t posToReturn = lastProcessedPos;

	if (currentlyPlayingReversed) {
		posToReturn = loopLength - posToReturn;
	}

	return posToReturn;
}

int32_t Clip::getLastProcessedPos() const {
	return lastProcessedPos;
}

Clip* Clip::getClipBeingRecordedFrom() {
	if (beingRecordedFromClip) {
		return beingRecordedFromClip;
	}
	else {
		return this;
	}
}

bool Clip::isArrangementOnlyClip() const {
	return (section == 255);
}

bool Clip::isActiveOnOutput() {
	return (output->getActiveClip() == this);
}

// Note: it's now the caller's job to increment currentPos before calling this! But we check here whether it's looped
// and needs setting back to "0". We may change the TimelineCounter in the modelStack if new Clip got created.
void Clip::processCurrentPos(ModelStackWithTimelineCounter* modelStack, uint32_t ticksSinceLast) {

	// Firstly, a bit of stuff that has to be dealt with ideally before calling posReachedEnd(), and definitely before
	// we think about pingponging while in reverse. The consequence of not doing this is only apparent in one special
	// case, where a NoteRow contains just one tail-less sound (e.g. kick sample) right on beat "0". Pingponging breaks
	// in such a case. Reason being, when coming back from right to left, lastProcessedPos keeps going into the
	// negative, because there are no events, and eventually reaches -loopLength when we get here. We need to have our
	// wrapping-negative-lastProcessedPos-to-positive code here at the start, so it can be correctly wrapped up to
	// exactly 0 - because various places below check if lastProcessedPos == 0.
	if (currentlyPlayingReversed) {
		// So yeah, if actually got left of zero, it's time to loop/wrap. Normally this wouldn't happen if pingponging
		// because direction changes right when we hit zero. Except the case discussed above, where actually our getting
		// left of 0 is something that happens when we start moving in reverse, regardless of whether it happened as
		// part of a pingpong.
		if (lastProcessedPos < 0) {

			// But in some cases, we might have got here and still need to pingpong (if length changed or something?),
			// so go check that. Actually wait, don't, because doing one normal pingpong from forward to reverse will
			// put us in this position, and we don't want to do a second pingpong right after, or else there's
			// effectively no proper pingpong! if (sequenceDirectionMode == SequenceDirection::PINGPONG) goto
			// doPingpongReversed;

			lastProcessedPos += loopLength;
			// repeatCount++;
		}
	}

	// If we've reached the end, need to call posReachedEnd() - but that just deals with stuff like extending and
	// appending Clips. It doesn't deal with the wrapping and pingponging stuff that this function is mostly concerned
	// with.
	int32_t endPos = currentlyPlayingReversed ? 0 : loopLength;
	if (lastProcessedPos == endPos && repeatCount >= 0) {
		posReachedEnd(modelStack); // This may alter length, changing what happens in the below if statements, which is
		                           // why we can't combine this.
		if (modelStack->getTimelineCounter() != this) {
			return; // Why exactly?
		}
	}

	int32_t ticksTilEnd;
	bool didPingpong = false;

	if (currentlyPlayingReversed) {
		// Normally we do the pingpong when we hit pos 0, so the direction will change and we'll start going right again
		// now, in time for NoteRows and stuff to know the direction as they're processed and predict what notes we're
		// going to hit next etc.
		if (!lastProcessedPos) { // Possibly only just became the case, above.
			repeatCount++;
			if (sequenceDirectionMode == SequenceDirection::PINGPONG) {
				lastProcessedPos = -lastProcessedPos; // In case it did get left of zero.
				currentlyPlayingReversed = !currentlyPlayingReversed;
				pingpongOccurred(modelStack);
				didPingpong = true;
				goto playingForwardNow;
			}
		}

		ticksTilEnd = lastProcessedPos;
		if (!ticksTilEnd) {
			ticksTilEnd = loopLength;
		}
	}

	else {
playingForwardNow:
		ticksTilEnd = loopLength - lastProcessedPos;
		if (ticksTilEnd
		    <= 0) { // Yes, note it might not always arrive directly at the end. When (Audio) Clip length is shortened,
			// the lastProcessedPos is altered, but it could be that many swung ticks have actually passed since we last
			// processed, so there might be a big jump forward and we end up past the loop point.

			lastProcessedPos -= loopLength;
			repeatCount++;

			if (sequenceDirectionMode == SequenceDirection::PINGPONG) {
				// Normally we'll have hit the exact loop point, meaning lastProcessedPos will have wrapped to 0, above.
				// But just in case we went further, and need to wrap back to somewhere nearish the right-hand edge of
				// the Clip...
				if (lastProcessedPos > 0) {
					lastProcessedPos = loopLength - lastProcessedPos;
				}
				currentlyPlayingReversed = !currentlyPlayingReversed;
				pingpongOccurred(modelStack);
				didPingpong = true;
			}
			ticksTilEnd += loopLength; // Yes, we might not be right at the loop point - see comment above.
		}
	}

	if (paramManager.mightContainAutomation()) {
		ModelStackWithThreeMainThings* modelStackWithThreeMainThings =
		    modelStack->addOtherTwoThingsButNoNoteRow(output->toModControllable(), &paramManager);

		if (didPingpong) {
			paramManager.notifyPingpongOccurred(modelStackWithThreeMainThings);
		}

		bool mayInterpolate = (output->type != OutputType::MIDI_OUT && output->type != OutputType::CV);
		paramManager.processCurrentPos(modelStackWithThreeMainThings, ticksSinceLast, currentlyPlayingReversed,
		                               didPingpong, mayInterpolate);
		if (paramManager.ticksTilNextEvent < playbackHandler.swungTicksTilNextEvent) {
			playbackHandler.swungTicksTilNextEvent = paramManager.ticksTilNextEvent;
		}
	}

	// At least make sure we come back at the end of this Clip
	if (ticksTilEnd < playbackHandler.swungTicksTilNextEvent) {
		playbackHandler.swungTicksTilNextEvent = ticksTilEnd;
	}
}

Error Clip::appendClip(ModelStackWithTimelineCounter* thisModelStack, ModelStackWithTimelineCounter* otherModelStack) {
	Clip* otherClip = (Clip*)otherModelStack->getTimelineCounter();
	if (paramManager.containsAnyParamCollectionsIncludingExpression()
	    && otherClip->paramManager.containsAnyParamCollectionsIncludingExpression()) {

		bool pingpongingGenerally = (otherClip->sequenceDirectionMode == SequenceDirection::PINGPONG);

		bool shouldReverseThisRepeat =
		    (pingpongingGenerally && (((uint32_t)loopLength / (uint32_t)otherClip->loopLength) & 1))
		    || (otherClip->sequenceDirectionMode == SequenceDirection::REVERSE);

		int32_t reverseThisRepeatWithLength = shouldReverseThisRepeat ? otherClip->loopLength : 0;

		paramManager.appendParamManager(
		    thisModelStack->addOtherTwoThingsButNoNoteRow(output->toModControllable(), &paramManager),
		    otherModelStack->addOtherTwoThingsButNoNoteRow(otherClip->output->toModControllable(),
		                                                   &otherClip->paramManager),
		    loopLength, reverseThisRepeatWithLength, pingpongingGenerally);
	}
	loopLength += otherClip->loopLength;

	return Error::NONE;
}

// Accepts any pos >= -length.
// Virtual function - gets extended by both InstrumentClip and AudioClip. They both invoke this,
// and are also required to call setPosForParamManagers() or do something equivalent - and that "something equivalent"
// allows InstrumentClip to save time by iterating through NoteRows only once.
void Clip::setPos(ModelStackWithTimelineCounter* modelStack, int32_t newPos, bool useActualPosForParamManagers) {

	// It's a bit complex and maybe not the best way for stuff to work, but newPos may be negative because
	// Session::armClipToStartOrSoloUsingQuantization() subtracts
	// playbackHandler.getNumSwungTicksInSinceLastActionedSwungTick() from it. And this bit of old code here deals with
	// that.
	if (newPos < 0) {
		newPos += loopLength;
		repeatCount = -1;
	}

	else {
		repeatCount = (uint32_t)newPos / (uint32_t)loopLength;
		newPos -= repeatCount * loopLength;
	}

	currentlyPlayingReversed =
	    (sequenceDirectionMode == SequenceDirection::REVERSE // Syncing pingponging with repeatCount is particularly
	                                                         // important for when resuming after
	     || (sequenceDirectionMode == SequenceDirection::PINGPONG
	         && (repeatCount & 1))); // recording a clone of this Clip from session to arranger.

	if (currentlyPlayingReversed) {
		if (newPos) {
			newPos = loopLength - newPos;
		}
		else {
			repeatCount--; // Cos it's going to get incremented as a side effect of reversed clips starting at pos 0
			               // after which they'll immediately wrap
		}
	}

	lastProcessedPos = newPos;

	expectEvent(); // Remember, this is a virtual function call - extended in InstrumentClip
}

// Returns whether it was actually begun
bool Clip::opportunityToBeginSessionLinearRecording(ModelStackWithTimelineCounter* modelStack, bool* newOutputCreated,
                                                    int32_t buttonPressLatency) {

	*newOutputCreated = false;

	if ((playbackHandler.recording != RecordingMode::OFF || scrubResampling)
	    && wantsToBeginLinearRecording(modelStack->song)) {

		// Allow addition to existing Action - one might have already been created because
		// note recorded slightly early just before end of count-in
		Action* action = actionLogger.getNewAction(ActionType::RECORD, ActionAddition::ALLOWED);

		if (isPendingOverdub) {
			*newOutputCreated = cloneOutput(modelStack);

			if (action != nullptr) {
				action->recordClipExistenceChange(modelStack->song, &modelStack->song->sessionClips, this,
				                                  ExistenceChangeType::CREATE);

				if (*newOutputCreated) {
					void* consMemory = GeneralMemoryAllocator::get().allocLowSpeed(sizeof(ConsequenceOutputExistence));
					if (consMemory != nullptr) {
						auto* cons = new (consMemory) ConsequenceOutputExistence(output, ExistenceChangeType::CREATE);
						action->addConsequence(cons);
					}
				}
			}
		}
		else {
			if (action != nullptr) {
				void* consMemory =
				    GeneralMemoryAllocator::get().allocLowSpeed(sizeof(ConsequenceClipBeginLinearRecord));
				if (consMemory != nullptr) {
					auto* cons = new (consMemory) ConsequenceClipBeginLinearRecord(this);
					action->addConsequence(cons);
				}
			}
		}

		originalLength = loopLength;
		isPendingOverdub = false;

		Error error = beginLinearRecording(modelStack, buttonPressLatency);
		if (error != Error::NONE) {
			display->displayError(error);
			return false;
		}

		if (action != nullptr) {
			actionLogger.updateAction(action); // Needed for vertical scroll reasons
		}

		return true;
	}
	return false;
}

void Clip::setPosForParamManagers(ModelStackWithTimelineCounter* modelStack, bool useLivePos) {

	if (paramManager.containsAnyParamCollectionsIncludingExpression()) {
		uint32_t pos = useLivePos ? getLivePos() : lastProcessedPos;
		ModelStackWithThreeMainThings* modelStackWithThreeMainThings =
		    modelStack->addOtherTwoThingsButNoNoteRow(output->toModControllable(), &paramManager);
		paramManager.setPlayPos(pos, modelStackWithThreeMainThings, currentlyPlayingReversed);
	}
}

Clip* Clip::getClipToRecordTo() {
	if (output->getActiveClip() && output->getActiveClip()->beingRecordedFromClip == this) {
		return output->getActiveClip();
	}
	else {
		return this;
	}
}

// Grabs automated values from current play-pos. To be called after a possible big change made to automation data, e.g.
// after an undo. This is only to be called if playbackHandler.isEitherClockActive().
void Clip::reGetParameterAutomation(ModelStackWithTimelineCounter* modelStack) {

	if (!isActiveOnOutput()) {
		return; // Definitely don't do this if we're not an active Clip!
	}

	if (paramManager.containsAnyParamCollectionsIncludingExpression()) {
		uint32_t actualPos = getLivePos();

		ModelStackWithThreeMainThings* modelStackWithThreeMainThings =
		    modelStack->addOtherTwoThingsButNoNoteRow(output->toModControllable(), &paramManager);
		paramManager.setPlayPos(actualPos, modelStackWithThreeMainThings, currentlyPlayingReversed);
	}
}

// This gets called on the "unique" copy of the original Clip
Error Clip::resumeOriginalClipFromThisClone(ModelStackWithTimelineCounter* modelStackOriginal,
                                            ModelStackWithTimelineCounter* modelStackClone) {

	// Take back control!
	activeIfNoSolo = false;
	beingRecordedFromClip = nullptr; // This now just gets set by endInstancesOfActiveClips()

	Clip* originalClip = (Clip*)modelStackOriginal->getTimelineCounter();
	originalClip->activeIfNoSolo =
	    true; // Must set this before calling setPos, otherwise, ParamManagers won't know to expectEvent()

	// Deliberately leave lastProcessedPos as a pos potentially far beyond the length of the original Clip. setPos()
	// will see this and wrap the position itself - including for individual NoteRows with independent length.
	originalClip->setPos(modelStackOriginal, lastProcessedPos, true);

	transferVoicesToOriginalClipFromThisClone(modelStackOriginal, modelStackClone);

	expectNoFurtherTicks(modelStackClone->song, false);

	originalClip->resumePlayback(modelStackClone, false);

	output->setActiveClip(modelStackOriginal, PgmChangeSend::NEVER);

	return Error::NONE;
}

bool Clip::deleteSoundsWhichWontSound(Song* song) {
	return (output->isSkippingRendering() && !song->isClipActive(this)
	        && this != view.activeModControllableModelStack.getTimelineCounterAllowNull()
	        && this != song->syncScalingClip);
}

void Clip::beginInstance(Song* song, int32_t arrangementRecordPos) {

	int32_t clipInstanceI = output->clipInstances.getNumElements();
	ClipInstance* clipInstance;

	// If there's a previous instance, make sure it doesn't cut into the new one. This is only actually necessary if
	// doing a "late start"
	if (clipInstanceI) {
		clipInstance = output->clipInstances.getElement(clipInstanceI - 1);
		int32_t maxLength = arrangementRecordPos - clipInstance->pos;

		if (maxLength <= 0) { // Shouldn't normally go below 0...
			int32_t numInstancesBefore = output->clipInstances.getNumElements();
			song->deletingClipInstanceForClip(output, clipInstance->clip, nullptr, false); // Calls audio routine...
			clipInstanceI--;
			// That can remove the ClipInstance itself (for an arrangement-only Clip, whose deletion takes its
			// instances with it), so don't keep the old pointer: reuse the slot if it's still there, otherwise a new
			// one gets inserted there below
			if (output->clipInstances.getNumElements() == numInstancesBefore) {
				clipInstance = output->clipInstances.getElement(clipInstanceI);
				goto setupClipInstance;
			}
		}
		else {
			if (clipInstance->length > maxLength) {
				clipInstance->length = maxLength;
			}
		}
	}

	if (output->clipInstances.insertAtIndex(clipInstanceI) == Error::NONE) {
		clipInstance = output->clipInstances.getElement(clipInstanceI);
setupClipInstance:
		clipInstance->clip = this;
		clipInstance->length = loopLength;
		clipInstance->pos = arrangementRecordPos;
	}
}

void Clip::endInstance(int32_t arrangementRecordPos, bool evenIfOtherClip) {
	int32_t clipInstanceI = output->clipInstances.search(arrangementRecordPos, LESS);
	if (clipInstanceI >= 0) {
		ClipInstance* clipInstance = output->clipInstances.getElement(clipInstanceI);

		// evenIfOtherClip is an emergency hung over New Year's Day 2019 fix to the problem where this could get called
		// on the wrong Clip (same Instrument though) because getClipToRecordTo() returns wrong Clip because activeClip
		// has already been changed on Instrument because other Clip became it already in same launch.
		if (clipInstance->clip == this || evenIfOtherClip) {
			clipInstance->length = arrangementRecordPos - clipInstance->pos;
		}
	}

	beingRecordedFromClip = nullptr;
}

// Returns error code
// This whole function is virtual and overridden in (and sometimes called from) InstrumentClip, so don't worry about
// MIDI / CV cases - they're dealt with there
Error Clip::undoDetachmentFromOutput(ModelStackWithTimelineCounter* modelStack) {

	ModControllable* modControllable = output->toModControllable();

	bool success = modelStack->song->getBackedUpParamManagerPreferablyWithClip((ModControllableAudio*)modControllable,
	                                                                           this, &paramManager);

	if (!success) {
		if (ALPHA_OR_BETA_VERSION) {
			FREEZE_WITH_ERROR("E245");
		}
		return Error::BUG;
	}

	ModelStackWithThreeMainThings* modelStackWithThreeMainThings =
	    modelStack->addOtherTwoThingsButNoNoteRow(modControllable, &paramManager);

	paramManager.trimToLength(loopLength, modelStackWithThreeMainThings, nullptr, false);

	return Error::NONE;
}

// ----- TimelineCounter implementation -------

int32_t Clip::getLoopLength() const {
	// If being recorded, it's auto extending, so won't loop
	if (false && beingRecordedFromClip) {
		return 2147483647;

		// Or, normal case
	}
	else {
		return loopLength;
	}
}

bool Clip::isPlayingAutomationNow() const {
	return (currentSong->isClipActive(this)
	        || (beingRecordedFromClip && currentSong->isClipActive(beingRecordedFromClip)));
}

bool Clip::backtrackingCouldLoopBackToEnd() const {
	return (repeatCount > 0);
}

int32_t Clip::getPosAtWhichPlaybackWillCut(ModelStackWithTimelineCounter const* modelStack) const {
	return currentPlaybackMode->getPosAtWhichClipWillCut(modelStack);
}

void Clip::getSuggestedParamManager(Clip* newClip, ParamManagerForTimeline** suggestedParamManager, Sound* sound) {
	*suggestedParamManager = &newClip->paramManager;
}

TimelineCounter* Clip::getTimelineCounterToRecordTo() {
	return getClipToRecordTo();
}

void Clip::getActiveModControllable(ModelStackWithTimelineCounter* modelStack) {
	modelStack->addOtherTwoThingsButNoNoteRow(output->toModControllable(), &paramManager);
}

void Clip::expectEvent() {
	playbackHandler.expectEvent();
}

void Clip::scrubJump(int32_t pos, int64_t atTick) {
	scrub.jumpToPos = pos;
	scrub.jumpAtTick = atTick;
	playbackHandler.expectEvent();
}

void Clip::setScrubLoop(int32_t start, int32_t end) {
	scrub.loopStart = start;
	scrub.loopEnd = end;
	playbackHandler.expectEvent();
}

void Clip::processScrubEvents(int64_t now) {
	if (scrubEvents.empty()) {
		return;
	}
	int64_t const from = scrub.eventsDoneTo >= 0 ? scrub.eventsDoneTo : now - 1;
	scrub.eventsDoneTo = now;

	int64_t nextTick = INT64_MAX;

	for (ScrubEvent const& event : scrubEvents) {
		ScrubSlot const& slot = currentSong->scrubSlots[event.slot];
		if (!slot.playing || slot.length <= 0) {
			continue;
		}
		// When it next comes round after the ticks we've already looked at
		int64_t tick = slot.anchor + event.tick % slot.length;
		if (tick <= from) {
			tick += ((from - tick) / slot.length + 1) * slot.length;
		}
		if (tick <= now) {
			// Pitch events don't touch the loop or the jump (see applyScrubEvent), so they're safe to let through a
			// beat repeat: a recorded transpose carries on while the repeat holds the slice. Random pitch owns the
			// transpose while it rolls and puts it back afterwards, so nothing passes during that.
			bool const pitch = event.kind == ScrubEventKind::OCTAVE || event.kind == ScrubEventKind::TRANSPOSE;
			if ((pitch || !scrub.repeatHeld) && !scrub.randomHeld && !scrub.shuffleHeld) {
				applyScrubEvent(event, tick);
			}
			tick += ((now - tick) / slot.length + 1) * slot.length;
		}
		nextTick = std::min(nextTick, tick);
	}

	if (nextTick - now < playbackHandler.swungTicksTilNextEvent) {
		playbackHandler.swungTicksTilNextEvent = static_cast<int32_t>(nextTick - now);
	}
}

void Clip::applyScrubEvent(ScrubEvent const& event, int64_t tick) {
	if (event.kind == ScrubEventKind::OCTAVE || event.kind == ScrubEventKind::TRANSPOSE) {
		scrubSetPitch(event.kind == ScrubEventKind::OCTAVE ? event.a * 12 : event.a);
		return;
	}
	scrubSetDirection(event.reversed != 0);
	if (event.kind == ScrubEventKind::REVERSE || event.a >= loopLength) {
		return;
	}
	bool const isLoop = event.kind == ScrubEventKind::LOOP && event.b > event.a;
	scrub.loopStart = isLoop ? event.a : -1;
	scrub.loopEnd = isLoop ? std::min(event.b, loopLength) : -1;
	scrub.jumpToPos = event.kind == ScrubEventKind::RESET ? scrubGridPos(tick) : event.a;
	scrub.jumpAtTick = tick;
}

scrub_pitch::ScaleSteps scrub_pitch::scaleSteps;

void Clip::clearScrub() {
	scrubEndRandomStep(false);
	scrubEndRandomPitch();
	scrub = Scrub{};
}

void Clip::scrubEndRandomPitch() {
	if (scrub.pitchOn) {
		scrub.pitchOn = false;
		scrubSetScaleSteps(0);
		scrubSetTranspose(scrub.pitchBase);
	}
}

void Clip::scrubEndRandomStep(bool keepSound) {
	scrub.stepUntil = -1;
	scrub.retrigLength = 0;
	if (scrub.revOn) {
		scrub.revOn = false;
		if (keepSound) {
			scrubSetDirection(false);
		}
		else {
			scrubFlip(false);
		}
	}
}

void Clip::scrubSetPitch(int32_t semitones) {
	if (scrub.pitchOn) {
		scrub.pitchOn = false;
		scrubSetScaleSteps(0);
	}
	scrubSetTranspose(semitones);
}

int32_t Clip::scrubRandomStepLength() const {
	int32_t step = 0;
	switch (scrubRandomStep) {
	case 1:
		step = currentSong->getSixteenthNoteLength();
		break;
	case 2:
		step = currentSong->getSixteenthNoteLength() * 2;
		break;
	case 3:
		step = currentSong->getQuarterNoteLength();
		break;
	default:
		step = loopLength / 16;
		break;
	}
	return std::max<int32_t>(step, 1);
}

bool Clip::scrubToggleLock() {
	if (scrub.lockStart >= 0) {
		scrub.lockStart = -1;
		return false;
	}
	if (!scrubRandomOn || scrubRolls.empty()) {
		return false;
	}
	static constexpr int32_t kBars[kNumLockLengths] = {1, 2, 4};
	int32_t const step = scrubRandomStepLength();
	int32_t const length =
	    std::clamp<int32_t>(currentSong->getBarLength() * kBars[scrubLockBars] / step, 1, kMaxLockLength);
	// The last whole window, as the one we're in is only partly rolled
	int64_t const lockStart = (playbackHandler.lastSwungTickActioned / step / length - 1) * length;
	if (lockStart < 0) {
		return false;
	}
	scrub.lockStart = lockStart;
	scrub.lockLength = length;
	scrub.lockStepLength = step;
	return true;
}

Clip::ScrubRoll Clip::scrubRollDice(int32_t playedStep) {
	ScrubRoll roll;
	roll.step = static_cast<int8_t>(playedStep);
	if (scrubRetrigChance > 0 && random(99) < scrubRetrigChance) {
		roll.retrig = (scrubRetrigRate < 3 ? scrubRetrigRate : random(2)) + 1;
	}
	if (scrubPitchChance > 0 && random(99) < scrubPitchChance) {
		bool inKey = false;
		roll.pitch = static_cast<int8_t>(scrubRandomPitchValue(inKey));
		roll.flags |= inKey ? kRollInKey : 0;
	}
	if (scrubRevChance > 0 && scrubMayReverse() && random(99) < scrubRevChance) {
		roll.flags |= kRollReversed;
	}
	return roll;
}

// Never 0, which would be no change at all
int32_t Clip::scrubRandomPitchValue(bool& inKey) {
	static constexpr int32_t kRanges[] = {2, 7, 12};
	int32_t const range = kRanges[std::min<int32_t>(scrubPitchRange, 2)];
	uint16_t const scale = currentSong->key.modeNotes.toBits();
	inKey = scrubPitchInKey && scrubPitchesInKey();
	if (inKey) {
		int32_t const degrees = scrub_pitch::scaleSize(scale);
		static constexpr int32_t kDegreeRanges[] = {1, 4};
		int32_t const reach = scrubPitchRange >= 2 ? degrees : kDegreeRanges[scrubPitchRange];
		if (scrubPitchRange >= 3) {
			return random(1) ? degrees : -degrees;
		}
		int32_t const offset = random(reach * 2 - 1) - reach;
		return offset >= 0 ? offset + 1 : offset;
	}
	if (scrubPitchRange >= 3) {
		return random(1) ? 12 : -12;
	}
	if (scrubPitchInKey) {
		// Kits and audio clips move as a whole, by an interval the scale has
		int8_t candidates[24];
		int32_t numCandidates = 0;
		for (int32_t offset = -range; offset <= range; offset++) {
			if (offset != 0 && scrub_pitch::intervalInKey(offset, scale)) {
				candidates[numCandidates++] = static_cast<int8_t>(offset);
			}
		}
		return numCandidates > 0 ? candidates[random(numCandidates - 1)] : 12;
	}
	int32_t const offset = random(range * 2 - 1) - range;
	return offset >= 0 ? offset + 1 : offset;
}

void Clip::scrubApplyPitch(int32_t ramp) {
	if (scrub.rollPitch == 0 && ramp == 0) {
		scrubEndRandomPitch();
		return;
	}
	if (!scrub.pitchOn) {
		scrub.pitchBase = static_cast<int8_t>(scrubGetTranspose());
		scrub.pitchOn = true;
	}
	int32_t semitones = scrub.pitchBase + ramp;
	if (scrub.rollInKey) {
		scrubSetScaleSteps(scrub.rollPitch);
	}
	else {
		scrubSetScaleSteps(0);
		semitones += scrub.rollPitch;
	}
	scrubSetTranspose(std::clamp<int32_t>(semitones, -24, 24));
}

namespace {
/// Which step a shuffle jumps to. Deliberately a hash of the song's step rather than random(), because every Clip has
/// to work out the same answer for the same step - that is what makes them land together.
[[nodiscard]] int32_t scrubShuffleStep(int64_t songStep, int32_t numSteps) {
	uint64_t x = static_cast<uint64_t>(songStep) + 0x9E3779B97F4A7C15ull;
	x ^= x >> 30;
	x *= 0xBF58476D1CE4E5B9ull;
	x ^= x >> 27;
	x *= 0x94D049BB133111EBull;
	x ^= x >> 31;
	return static_cast<int32_t>(x % static_cast<uint64_t>(numSteps));
}
} // namespace

int32_t Clip::scrubRandomRoll(int32_t pos, int64_t now) {
	bool const looping = scrub.loopStart >= 0 && scrub.loopEnd > scrub.loopStart;
	int32_t const start = looping ? scrub.loopStart : 0;
	int32_t const end = looping ? scrub.loopEnd : loopLength;
	int32_t const step = scrubRandomStepLength();
	int32_t const numSteps = (end - start) / step;
	if (numSteps < 2 || pos < start || pos >= end) {
		return -1;
	}
	int32_t const stepNow = (pos - start) / step;
	if (stepNow == scrub.randomStep) {
		return -1;
	}
	scrub.randomStep = stepNow;
	int64_t const songStep = now / step;

	// A change of step length leaves the locked rolls meaningless
	if (scrub.lockStart >= 0 && scrub.lockStepLength != step) {
		scrub.lockStart = -1;
	}

	ScrubRoll roll;
	if (scrub.lockStart >= 0 && !scrub.randomHeld && !scrub.shuffleHeld && scrubRandomOn) {
		roll = scrubRolls[(scrub.lockStart + songStep % scrub.lockLength) % kNumScrubRolls];
		if (roll.step >= numSteps) {
			roll = ScrubRoll{};
		}
	}
	else {
		if (scrub.shuffleHeld) {
			roll.step = static_cast<int8_t>(scrubShuffleStep(songStep, numSteps));
		}
		else if (scrub.randomHeld || random(99) < scrubRandomChance) {
			roll.step = static_cast<int8_t>(random(numSteps - 1));
		}
		// Random all and shuffle on the drop row only jump
		if (!scrubRandomOn || scrub.shuffleHeld) {
			if (roll.step < 0) {
				return -1;
			}
			scrub.randomStep = roll.step;
			return start + roll.step * step + (pos - start) % step;
		}
		ScrubRoll const dice = scrubRollDice(roll.step >= 0 ? roll.step : stepNow);
		roll = dice;
		if (scrubRolls.empty()) {
			try {
				scrubRolls.resize(kNumScrubRolls);
			} catch (deluge::exception e) {
				// No lock then, the rolls still happen
			}
		}
		if (!scrubRolls.empty()) {
			scrubRolls[songStep % kNumScrubRolls] = roll;
		}
	}

	int32_t newPos = -1;
	if (roll.step >= 0 && roll.step != stepNow) {
		scrub.randomStep = roll.step;
		newPos = start + roll.step * step + (pos - start) % step;
	}

	int32_t const stepPos = newPos >= 0 ? newPos : pos;
	int32_t const intoStep = (stepPos - start) % step;
	int32_t stepStart = stepPos - intoStep;
	static constexpr int32_t kDivisions[] = {1, 2, 4}; // Of a sixteenth
	int32_t const retrigLength =
	    roll.retrig > 0 ? currentSong->getSixteenthNoteLength() / kDivisions[roll.retrig - 1] : 0;
	// Not inside a sub-loop, whose own looping would fight the repeats
	bool const retrig = !looping && retrigLength > 0 && retrigLength < step;
	bool const reverse = !looping && (roll.flags & kRollReversed) && scrubMayReverse();
	if (retrig || reverse) {
		scrub.stepUntil = now + step - intoStep;
		scrub.stepNext = stepStart + step;
		scrub.stepLength = step;
		// Reversed, the step's sound runs from its end to its start, which is this stretch of the Clip
		if (reverse) {
			scrubFlip(true);
			scrub.revOn = true;
			stepStart = loopLength - stepStart - step;
			newPos = stepStart + intoStep;
		}
		scrub.retrigStart = stepStart;
		scrub.retrigLength = retrig ? retrigLength : 0;
	}

	scrub.rollPitch = roll.pitch;
	scrub.rollInKey = (roll.flags & kRollInKey) != 0;
	scrubApplyPitch(0);
	return newPos;
}

int32_t Clip::scrubRetrigPos(int64_t now) {
	if (scrub.retrigLength <= 0) {
		int64_t const ticksTilEnd = scrub.stepUntil - now;
		if (ticksTilEnd < playbackHandler.swungTicksTilNextEvent) {
			playbackHandler.swungTicksTilNextEvent = static_cast<int32_t>(ticksTilEnd);
		}
		return -1;
	}
	int32_t intoRepeat = lastProcessedPos - scrub.retrigStart;
	if (intoRepeat < 0) {
		intoRepeat += loopLength;
	}
	int32_t newPos = -1;
	if (intoRepeat >= scrub.retrigLength) {
		intoRepeat %= scrub.retrigLength;
		newPos = scrub.retrigStart + intoRepeat;
		// The ramp gets to an octave by the last repeat
		if (scrubRetrigRamp != 0) {
			int32_t const repeats = scrub.stepLength / scrub.retrigLength;
			int32_t const repeat =
			    static_cast<int32_t>((scrub.stepLength - (scrub.stepUntil - now)) / scrub.retrigLength);
			int32_t const ramp = repeats > 1 ? std::min<int32_t>(12 * repeat / (repeats - 1), 12) : 0;
			scrubApplyPitch(scrubRetrigRamp == 1 ? ramp : -ramp);
		}
	}
	int64_t const ticksTilRepeat = std::min<int64_t>(scrub.retrigLength - intoRepeat, scrub.stepUntil - now);
	if (ticksTilRepeat < playbackHandler.swungTicksTilNextEvent) {
		playbackHandler.swungTicksTilNextEvent = static_cast<int32_t>(ticksTilRepeat);
	}
	return newPos;
}

void Clip::limitWaitToScrubRandomStep() {
	int32_t const start = scrub.loopStart >= 0 ? scrub.loopStart : 0;
	int32_t const step = scrubRandomStepLength();
	int32_t const ticksTilStep = step - (lastProcessedPos - start) % step;
	if (ticksTilStep > 0 && ticksTilStep < playbackHandler.swungTicksTilNextEvent) {
		playbackHandler.swungTicksTilNextEvent = ticksTilStep;
	}
}

// Returns true if the playhead was moved, in which case playback has already been resumed from the new position.
bool Clip::processScrub(ModelStackWithTimelineCounter* modelStack) {
	if (!scrubAllowed()) {
		return false;
	}

	int64_t const now = playbackHandler.lastSwungTickActioned;
	int32_t newPos = -1;

	if (currentPlaybackMode == &session) {
		processScrubEvents(now);
	}

	// A jump left over from before the Clip was stopped is stale
	if (scrub.jumpAtTick >= 0 && now - scrub.jumpAtTick > loopLength) {
		scrub.jumpAtTick = -1;
	}

	if (scrub.jumpAtTick >= 0) {
		if (now >= scrub.jumpAtTick) {
			newPos = scrub.jumpToPos + static_cast<int32_t>(now - scrub.jumpAtTick);
			scrub.jumpAtTick = -1;
		}
		else {
			int32_t const ticksTilJump = static_cast<int32_t>(scrub.jumpAtTick - now);
			if (ticksTilJump < playbackHandler.swungTicksTilNextEvent) {
				playbackHandler.swungTicksTilNextEvent = ticksTilJump;
			}
		}
	}
	// The sub-loop only takes over once a pending jump into it has happened
	else if (scrub.loopStart >= 0 && scrub.loopEnd > scrub.loopStart) {
		if (lastProcessedPos >= scrub.loopEnd || lastProcessedPos < scrub.loopStart) {
			int32_t const overshoot = lastProcessedPos >= scrub.loopEnd ? lastProcessedPos - scrub.loopEnd : 0;
			if (scrub.pendingLoopEnd > scrub.loopStart) {
				scrub.loopEnd = scrub.pendingLoopEnd;
			}
			scrub.pendingLoopEnd = -1;
			newPos = scrub.loopStart + overshoot % (scrub.loopEnd - scrub.loopStart);
		}
		else {
			int32_t const ticksTilLoopEnd = scrub.loopEnd - lastProcessedPos;
			if (ticksTilLoopEnd < playbackHandler.swungTicksTilNextEvent) {
				playbackHandler.swungTicksTilNextEvent = ticksTilLoopEnd;
			}
		}
	}

	bool const randomOn = (scrubRandomOn || scrub.randomHeld || scrub.shuffleHeld) && !scrub.repeatHeld
	                      && currentPlaybackMode == &session;
	// A cut or loop takes over from a step being retriggered or reversed
	if (scrub.stepUntil >= 0 && (!randomOn || newPos >= 0 || scrub.jumpAtTick >= 0)) {
		scrubEndRandomStep(true);
	}
	if (!scrubRandomOn) {
		scrubEndRandomPitch();
		scrub.lockStart = -1;
	}
	if (randomOn && newPos < 0 && scrub.jumpAtTick < 0) {
		if (scrub.stepUntil >= 0 && now < scrub.stepUntil) {
			newPos = scrubRetrigPos(now);
		}
		else {
			int32_t pos = lastProcessedPos;
			bool moved = false;
			// The step is over: on from where it would have got to by playing through, the right way round
			if (scrub.stepUntil >= 0) {
				pos = (scrub.stepNext + static_cast<int32_t>(now - scrub.stepUntil)) % loopLength;
				moved = scrub.revOn || pos != lastProcessedPos;
				scrubEndRandomStep(false);
			}
			int32_t const rolled = scrubRandomRoll(pos, now);
			newPos = rolled >= 0 ? rolled : (moved ? pos : -1);
		}
	}

	if (newPos < 0) {
		if (randomOn) {
			limitWaitToScrubRandomStep();
		}
		return false;
	}

	scrubMoveTo(modelStack, newPos % loopLength);
	if (randomOn) {
		limitWaitToScrubRandomStep();
	}

	// The base class worked out when to come back from the old position
	int32_t const ticksTilEnd = loopLength - lastProcessedPos;
	if (ticksTilEnd < playbackHandler.swungTicksTilNextEvent) {
		playbackHandler.swungTicksTilNextEvent = ticksTilEnd;
	}
	if (scrub.loopEnd > lastProcessedPos && scrub.loopEnd - lastProcessedPos < playbackHandler.swungTicksTilNextEvent) {
		playbackHandler.swungTicksTilNextEvent = scrub.loopEnd - lastProcessedPos;
	}
	return true;
}

// Returns false if can't because in card routine
// occupancyMask can be NULL
bool Clip::renderAsSingleRow(ModelStackWithTimelineCounter* modelStack, TimelineView* editorScreen, int32_t xScroll,
                             uint32_t xZoom, RGB* image, uint8_t occupancyMask[], bool addUndefinedArea,
                             int32_t noteRowIndexStart, int32_t noteRowIndexEnd, int32_t xStart, int32_t xEnd,
                             bool allowBlur, bool drawRepeats) {

	std::fill(&image[xStart], &image[xStart] + (xEnd - xStart), gui::colours::black);
	if (occupancyMask) {
		memset(&occupancyMask[xStart], 0, (xEnd - xStart));
	}

	return true;
}

void Clip::writeToFile(Serializer& writer, Song* song) {

	char const* xmlTag = getXMLTag();

	writer.writeOpeningTagBeginning(xmlTag, true);

	writeDataToFile(writer, song);

	Clip::writeMidiCommandsToFile(writer, song);

	writer.writeClosingTag(xmlTag, true, true);
}

void Clip::writeDataToFile(Serializer& writer, Song* song) {

	writer.writeAttribute("isPlaying", activeIfNoSolo);
	writer.writeAttribute("isSoloing", soloingInSessionMode);
	writer.writeAttribute("isArmedForRecording", armedForRecording);
	writer.writeAttribute("length", loopLength);
	if (sequenceDirectionMode != SequenceDirection::FORWARD) {
		writer.writeAttribute("sequenceDirection", sequenceDirectionModeToString(sequenceDirectionMode));
	}
	if (timeSignatureOverride.has_value()) {
		std::array<char, 64> text{};
		timeSignatureOverride->toString(text.data(), text.size());
		writer.writeAttribute("timeSignature", text.data());
	}
	writer.writeAttribute("colourOffset", colourOffset);
	if (section != 255) {
		writer.writeAttribute("section", section);
	}
	if (scrubRandomOn || scrubRandomChance != 100) {
		writer.writeAttribute("scrubRandom", scrubRandomChance | (scrubRandomOn << 8));
	}
	int32_t const randomFx = scrubRetrigChance | (scrubPitchChance << 8) | (scrubRandomStep << 16)
	                         | (scrubRetrigRate << 20) | (scrubPitchRange << 24);
	if (randomFx != (1 << 20 | 1 << 24)) {
		writer.writeAttribute("scrubRandomFx", randomFx);
	}
	int32_t const randomFx2 = scrubRevChance | (scrubRetrigRamp << 8) | (scrubPitchInKey << 10) | (scrubLockBars << 11);
	if (randomFx2 != 0) {
		writer.writeAttribute("scrubRandomFx2", randomFx2);
	}
	if (!scrubEvents.empty()) {
		writer.writeAttributeHexBytes("scrubEvents", reinterpret_cast<uint8_t*>(scrubEvents.data()),
		                              static_cast<int32_t>(scrubEvents.size() * sizeof(ScrubEvent)));
	}

	// writer.writeTag("activeModFunction", modKnobMode);

	if (getCurrentClip() == this) {
		if (getRootUI()->toClipMinder()) {
			writer.writeAttribute("beingEdited", 1);
		}
		else {
			writer.writeAttribute("selected", 1);
		}
	}
	if (song->getSyncScalingClip() == this) {
		writer.writeAttribute("isSyncScaleClip", 1);
	}
	if (launchStyle != LaunchStyle::DEFAULT) {
		writer.writeAttribute("launchStyle", launchStyleToString(launchStyle));
	}
}

void Clip::writeMidiCommandsToFile(Serializer& writer, Song* song) {
	muteMIDICommand.writeNoteToFile(writer, "muteMidiCommand");
}

void Clip::readTagFromFile(Deserializer& reader, char const* tagName, Song* song, int32_t* readAutomationUpToPos) {

	if (!strcmp(tagName, "isPlaying")) {
		activeIfNoSolo = reader.readTagOrAttributeValueInt();
	}

	else if (!strcmp(tagName, "isSoloing")) {
		soloingInSessionMode = reader.readTagOrAttributeValueInt();
	}

	else if (!strcmp(tagName, "scrubRandom")) {
		int32_t const value = reader.readTagOrAttributeValueInt();
		scrubRandomOn = (value & 256) != 0;
		scrubRandomChance = std::clamp<int32_t>(value & 255, 0, 100);
	}
	else if (!strcmp(tagName, "scrubRandomFx")) {
		int32_t const value = reader.readTagOrAttributeValueInt();
		scrubRetrigChance = std::clamp<int32_t>(value & 255, 0, 100);
		scrubPitchChance = std::clamp<int32_t>((value >> 8) & 255, 0, 100);
		scrubRandomStep = ((value >> 16) & 15) % kNumRandomSteps;
		scrubRetrigRate = ((value >> 20) & 15) % kNumRetrigRates;
		scrubPitchRange = ((value >> 24) & 15) % kNumPitchRanges;
	}
	else if (!strcmp(tagName, "scrubRandomFx2")) {
		int32_t const value = reader.readTagOrAttributeValueInt();
		scrubRevChance = std::clamp<int32_t>(value & 255, 0, 100);
		scrubRetrigRamp = ((value >> 8) & 3) % kNumRetrigRamps;
		scrubPitchInKey = (value >> 10) & 1;
		scrubLockBars = ((value >> 11) & 3) % kNumLockLengths;
	}

	else if (!strcmp(tagName, "scrubEvents")) {
		try {
			scrubEvents.resize(kMaxScrubEvents + 1); // One spare so that the end of the value is always reached
			int32_t const numBytes = reader.readTagOrAttributeValueHexBytes(
			    reinterpret_cast<uint8_t*>(scrubEvents.data()), (kMaxScrubEvents + 1) * sizeof(ScrubEvent));
			scrubEvents.resize(std::min<int32_t>(numBytes / sizeof(ScrubEvent), kMaxScrubEvents));
			for (ScrubEvent& event : scrubEvents) {
				event.slot = std::min<uint8_t>(event.slot, kNumScrubSlots - 1);
			}
		} catch (deluge::exception e) {
			scrubEvents.clear();
		}
	}

	else if (!strcmp(tagName, "isArmedForRecording")) {
		armedForRecording = reader.readTagOrAttributeValueInt();
	}

	else if (!strcmp(tagName, "status")) { // For backwards compatibility
		soloingInSessionMode = false;
		int32_t newStatus = reader.readTagOrAttributeValueInt();
		activeIfNoSolo = (newStatus == 2);
	}

	else if (!strcmp(tagName, "section")) {
		section = reader.readTagOrAttributeValueInt();
		section = std::min(section, (uint8_t)(kMaxNumSections - 1));
	}

	else if (!strcmp(tagName, "trackLength") || !strcmp(tagName, "length")) {
		loopLength = reader.readTagOrAttributeValueInt();
		loopLength = std::max((int32_t)1, loopLength);
		originalLength = loopLength; // it's 0 otherwise, which is fine except for audio clips
		*readAutomationUpToPos = loopLength;
	}

	else if (!strcmp(tagName, "colourOffset")) {
		colourOffset = reader.readTagOrAttributeValueInt();
	}

	else if (!strcmp(tagName, "beingEdited")) {
		if (reader.readTagOrAttributeValueInt()) {
			song->setCurrentClip(this);
			song->inClipMinderViewOnLoad = true;
		}
	}

	else if (!strcmp(tagName, "selected")) {
		if (reader.readTagOrAttributeValueInt()) {
			song->setCurrentClip(this);
			song->inClipMinderViewOnLoad = false;
		}
	}

	else if (!strcmp(tagName, "isSyncScaleTrack") || !strcmp(tagName, "isSyncScaleClip")) {
		bool is = reader.readTagOrAttributeValueInt();

		// This is naughty - inputTickScaleClip shouldn't be accessed directly. But for simplicity, I'm using it to hold
		// this Clip for now, and then in song.cpp this gets made right in a moment...
		if (is) {
			song->syncScalingClip = this;
		}
	}

	else if (!strcmp(tagName, "muteMidiCommand")) {
		muteMIDICommand.readNoteFromFile(reader);
	}

	else if (!strcmp(tagName, "sequenceDirection")) {
		sequenceDirectionMode = stringToSequenceDirectionMode(reader.readTagOrAttributeValue());
	}

	else if (!strcmp(tagName, "timeSignature")) {
		// An invalid one is ignored: the clip follows its section.
		timeSignatureOverride = TimeSignature::parse(reader.readTagOrAttributeValue());
	}

	else if (!strcmp(tagName, "launchStyle")) {
		launchStyle = stringToLaunchStyle(reader.readTagOrAttributeValue());
	}

	/*
	else if (!strcmp(tagName, "activeModFunction")) {
	    //modKnobMode = stringToInt(reader.readTagContents());
	    //modKnobMode = std::min(modKnobMode, (uint8_t)(NUM_MOD_BUTTONS - 1));
	}
	*/
}

void Clip::prepareForDestruction(ModelStackWithTimelineCounter* modelStack,
                                 InstrumentRemoval instrumentRemovalInstruction) {

	Output* oldOutput =
	    output; // There won't be an Instrument if the song is being deleted because it wasn't completely loaded

	modelStack->song->deleteBackedUpParamManagersForClip(this);

	if (output) {

		if (isActiveOnOutput() && playbackHandler.isEitherClockActive()) {
			expectNoFurtherTicks(modelStack->song); // Still necessary? Actually maybe... I can see that this would at
			                                        // least cause an AudioClip to abortRecording()...
		}

		detachFromOutput(modelStack, false);
	}

	if (oldOutput) { // One case where there won't be an Output is if the song is being deleted because it wasn't able
		             // to be completely loaded

		if (instrumentRemovalInstruction == InstrumentRemoval::DELETE_OR_HIBERNATE_IF_UNUSED) {
			modelStack->song->deleteOrHibernateOutputIfNoClips(oldOutput);
		}

		else if (instrumentRemovalInstruction == InstrumentRemoval::DELETE) {
			modelStack->song->deleteOutputThatIsInMainList(oldOutput);
		}
	}
}

// Virtual function, extended by InstrumentClip.
void Clip::posReachedEnd(ModelStackWithTimelineCounter* modelStack) {
	// If linear recording (which means it must be a loop / session playback if we reached the end)
	if (getCurrentlyRecordingLinearly()) {

		// If they exited recording mode (as in the illuminated RECORD button), don't auto extend
		if (playbackHandler.recording == RecordingMode::OFF) {
			finishLinearRecording(modelStack);
		}

		// Otherwise, do auto extend
		else {
			int32_t oldLength = loopLength;

			loopLength += originalLength;

			// Whichever view is showing this Clip needs to re-render, not just SessionView - e.g. in a clip view, the
			// area drawn as being past the end of the Clip just shrank.
			RootUI* rootUI = getRootUI();
			if (rootUI) {
				rootUI->clipNeedsReRendering(this);
			}

			// For InstrumentClips only, we record and make undoable the length-change here. For AudioClips, on the
			// other hand, it happens in one go at the end of the recording - because for those, if recording is aborted
			// part-way, the whole Clip is deleted. But, don't do this if this Clips still would get deleted as an
			// "abandoned overdub" (meaning it has no notes), cos if that happened, we definitely don't want to have a
			// consequence - pointer pointing to it!
			if (true || type != ClipType::AUDIO) {
				D_PRINTLN("getting new action");
				Action* action = actionLogger.getNewAction(ActionType::RECORD, ActionAddition::ALLOWED);
				if (action) {
					action->recordClipLengthChange(this, oldLength);
				}
			}
		}
	}
}

// Caller must call resumePlayback on this Clip, unless you have a good reason not to.
void Clip::lengthChanged(ModelStackWithTimelineCounter* modelStack, int32_t oldLength, Action* action) {

	if (loopLength < oldLength) {
		if (paramManager.containsAnyParamCollectionsIncludingExpression()) {
			ModelStackWithThreeMainThings* modelStackWithThreeMainThings =
			    modelStack->addOtherTwoThingsButNoNoteRow(output->toModControllable(), &paramManager);
			paramManager.trimToLength(loopLength, modelStackWithThreeMainThings, action);
		}

		// If current pos is after the new length, have to wrap that!
		if (playbackHandler.isEitherClockActive() && modelStack->song->isClipActive(this)) {
			if (lastProcessedPos >= loopLength) {
				int32_t extraLengthsDone = (uint32_t)lastProcessedPos / (uint32_t)loopLength;
				lastProcessedPos -= loopLength * extraLengthsDone;
				repeatCount += extraLengthsDone;
			}
			expectEvent();
		}
	}
}

// occupancyMask now optional
void Clip::drawUndefinedArea(int32_t xScroll, uint32_t xZoom, int32_t lengthToDisplay, RGB* rowImage,
                             uint8_t occupancyMask[], int32_t imageWidth, TimelineView* timelineView,
                             bool tripletsOnHere) {
	// If the visible pane extends beyond the end of the Clip, draw it as grey
	int32_t greyStart = timelineView->getSquareFromPos(lengthToDisplay - 1, nullptr, xScroll, xZoom) + 1;

	if (greyStart < 0) {
		greyStart = 0; // This actually happened in a song of Marek's, due to another bug, but best to check for this
	}

	if (greyStart < imageWidth) {
		std::fill(rowImage + greyStart, rowImage + greyStart + (imageWidth - greyStart), deluge::gui::colours::grey);
		if (occupancyMask) {
			memset(occupancyMask + greyStart, 64, imageWidth - greyStart);
		}
	}

	// Triplets view's undefined columns, or those past the bar on an odd time signature's page.
	if ((tripletsOnHere && timelineView->supportsTriplets()) || timelineView->getBarPageLayout(xZoom).active()) {
		for (int32_t xDisplay = 0; xDisplay < imageWidth; xDisplay++) {
			if (!timelineView->isSquareDefined(xDisplay, xScroll, xZoom)) {
				rowImage[xDisplay] = deluge::gui::colours::grey;

				if (occupancyMask) {
					occupancyMask[xDisplay] = 64;
				}
			}
		}
	}
}

void Clip::outputChanged(ModelStackWithTimelineCounter* modelStack, Output* newOutput) {

	// If we're currently playing and this Clip is active, we need to make it the Instrument's activeClip
	if (playbackHandler.playbackState && modelStack->song->isClipActive(this)) {
yesMakeItActive:
		newOutput->setActiveClip(modelStack);
	}

	else {
		// In any case, we want the newInstrument to have an activeClip, and if it doesn't yet have one, the supplied
		// Clip makes a perfect candidate
		if (!newOutput->getActiveClip()) {
			goto yesMakeItActive;
		}
	}
}

// Obviously don't call this for MIDI clips!
Error Clip::solicitParamManager(Song* song, ParamManager* newParamManager, Clip* favourClipForCloningParamManager) {

	// Occasionally, like for AudioClips changing their Output, they will actually have a paramManager already, so
	// everything's fine and we can return
	if (paramManager.containsAnyMainParamCollections()) {
		output->toModControllable()->bindPresetValues(&paramManager);
		return Error::NONE;
	}

	if (newParamManager) {
		paramManager.stealParamCollectionsFrom(newParamManager, true);
	}

	if (!paramManager.containsAnyMainParamCollections()) {

		ModControllable* modControllable = output->toModControllable();

		// If they're offering a Clip to just clone the ParamManager from...
		if (favourClipForCloningParamManager) {

			// Let's first just see if there already was a *perfect* backed-up one for this *exact* Clip, that we could
			// just have. If so, great, we're done.
			if (song->getBackedUpParamManagerForExactClip((ModControllableAudio*)modControllable, this,
			                                              &paramManager)) {
trimFoundParamManager:
				char modelStackMemory[MODEL_STACK_MAX_SIZE];
				ModelStackWithThreeMainThings* modelStackWithThreeMainThings =
				    setupModelStackWithThreeMainThingsButNoNoteRow(modelStackMemory, song, modControllable, this,
				                                                   &paramManager);
				paramManager.trimToLength(loopLength, modelStackWithThreeMainThings, nullptr,
				                          false); // oldLength actually has no consequence anyway
				output->toModControllable()->bindPresetValues(&paramManager);
				return Error::NONE;
			}

			// Ok, still here, let's do that cloning
			paramManager.cloneParamCollectionsFrom(&favourClipForCloningParamManager->paramManager, false, true);
			// That might not work if there was insufficient RAM - very unlikely - but we'll still try the other options
			// below
		}

		// If there wasn't one...
		if (!paramManager.containsAnyMainParamCollections()) {

			bool success = song->getBackedUpParamManagerPreferablyWithClip((ModControllableAudio*)modControllable, this,
			                                                               &paramManager);

			if (success) {
				goto trimFoundParamManager;
			}

			// Still no ParamManager, so copy it from another Clip
			Clip* otherClip = song->getClipWithOutput(output, false, this); // Exclude self
			if (otherClip) {

				Error error = paramManager.cloneParamCollectionsFrom(&otherClip->paramManager, false, true);

				if (error != Error::NONE) {
					FREEZE_WITH_ERROR("E050");
					return error;
				}
			}
			// Unless I've done something wrong, there *has* to be another Clip if the Output didn't have a backed-up
			// ParamManager. But, just in case
			else {
				FREEZE_WITH_ERROR("E051");
				return Error::UNSPECIFIED;
			}
		}
	}

	output->toModControllable()->bindPresetValues(&paramManager);
	return Error::NONE;
}

void Clip::clear(Action* action, ModelStackWithTimelineCounter* modelStack, bool clearAutomation,
                 bool clearSequenceAndMPE) {
	// the following code iterates through all param collections and clears automation and MPE separately
	// automation only gets cleared if clearAutomation is true
	// MPE only gets cleared if clearSequenceAndMPE is true
	ModelStackWithThreeMainThings* modelStackWithThreeMainThings =
	    modelStack->addOtherTwoThingsButNoNoteRow(output->toModControllable(), &paramManager);

	if (paramManager.containsAnyParamCollectionsIncludingExpression()) {
		ParamCollectionSummary* summary = paramManager.summaries;

		int32_t i = 0;

		while (summary->paramCollection) {

			ModelStackWithParamCollection* modelStackWithParamCollection =
			    modelStackWithThreeMainThings->addParamCollection(summary->paramCollection, summary);

			// Special case for MPE only - not even "mono" / Clip-level expression.
			if (i == paramManager.getExpressionParamSetOffset()) {
				if (clearSequenceAndMPE) {
					((ExpressionParamSet*)summary->paramCollection)
					    ->deleteAllAutomation(action, modelStackWithParamCollection);
				}
			}

			// Normal case (non MPE automation)
			else {
				if (clearAutomation) {
					summary->paramCollection->deleteAllAutomation(action, modelStackWithParamCollection);
				}
			}
			summary++;
			i++;
		}
	}
}

Error Clip::beginLinearRecording(ModelStackWithTimelineCounter* modelStack, int32_t buttonPressLatency) {

	// if we're not in a clip level view, set to the clip that's starting linear recording
	// todo: this should probably only happen if a single clip is recording linearly, but that's not tracked
	if (!getRootUI() || !getRootUI()->toClipMinder()) {
		modelStack->song->setCurrentClip(this);
	}
	return Error::NONE;
}

bool Clip::wantsToBeginLinearRecording(Song* song) {
	return (armedForRecording && song->syncScalingClip != this);
}

void Clip::setSequenceDirectionMode(ModelStackWithTimelineCounter* modelStack, SequenceDirection newMode) {
	bool reversedBefore = currentlyPlayingReversed;
	sequenceDirectionMode = newMode;

	if (newMode != SequenceDirection::PINGPONG) {
		currentlyPlayingReversed = (newMode == SequenceDirection::REVERSE);

		if (reversedBefore != currentlyPlayingReversed) {
			lastProcessedPos = loopLength - lastProcessedPos;
			if (playbackHandler.isEitherClockActive() && modelStack->song->isClipActive(this)) {
				resumePlayback(modelStack, true);
			}
		}
	}
}

int32_t Clip::getMaxLength() {
	return loopLength;
}

bool Clip::possiblyCloneForArrangementRecording(ModelStackWithTimelineCounter* modelStack) {

	if (playbackHandler.recording == RecordingMode::ARRANGEMENT && playbackHandler.isEitherClockActive()
	    && !isArrangementOnlyClip() && modelStack->song->isClipActive(this)) {

		if (output->getActiveClip() && output->getActiveClip()->beingRecordedFromClip == this) {
			modelStack->setTimelineCounter(output->getActiveClip());
		}

		else {

			if (!modelStack->song->arrangementOnlyClips.ensureEnoughSpaceAllocated(1)) {
				return false;
			}

			// Find the ClipInstance which we expect to have already been created
			int32_t clipInstanceI =
			    output->clipInstances.search(playbackHandler.getActualArrangementRecordPos() + 1, LESS);

			// If it can't be found (should be impossible), we'll just get out and leave everything the same, so at
			// least nothing will crash
			if (clipInstanceI < 0) {
				return false;
			}

			ClipInstance* clipInstance = output->clipInstances.getElement(clipInstanceI);

			if (type == ClipType::AUDIO) {

				// So, we want to create a bunch of repeats. Often there'll be many at the start which just repeat with
				// untouched params, so that can all be one ClipInstance

				if (repeatCount >= 1) {

					int32_t oldClipInstancePos = clipInstance->pos;

					clipInstance->length = repeatCount * loopLength;

					// And then we'll need a new ClipInstance for this new instance that we're gonna record some
					// automation on
					clipInstanceI++;

					Error error = output->clipInstances.insertAtIndex(clipInstanceI);
					if (error != Error::NONE) {
						return false;
					}

					clipInstance = output->clipInstances.getElement(clipInstanceI);

					clipInstance->pos = oldClipInstancePos + repeatCount * loopLength;
				}
			}

			Error error = clone(modelStack, true); // Puts the cloned Clip into the modelStack. Flattens reversing.
			if (error != Error::NONE) {
				return false;
			}

			Clip* newClip = (Clip*)modelStack->getTimelineCounter();

			newClip->detachFromSection(*modelStack->song);

			int32_t newLength = loopLength;

			if (type == ClipType::INSTRUMENT) {
				newLength *= (repeatCount + 1);
				// Yes, call this even if length is staying the same,  because there might be shorter NoteRows.
				newClip->increaseLengthWithRepeats(modelStack, newLength, IndependentNoteRowLengthIncrease::ROUND_UP,
				                                   true);
			}

			// Add to Song
			Output::SongWrite::addArrangementOnlyClip(modelStack->song, newClip); // Can't fail

			expectNoFurtherTicks(modelStack->song, false); // Don't sound

			clipInstance->clip = newClip;
			clipInstance->length = newLength;

			newClip->activeIfNoSolo =
			    true; // Must set this before calling setPos, otherwise, ParamManagers won't know to expectEvent()

			// Sort out new play-pos. Must "flatten" reversing.
			int32_t newPlayPos = lastProcessedPos;
			if (currentlyPlayingReversed) {
				newPlayPos = -newPlayPos;
				if (newPlayPos < 0) {
					newPlayPos += loopLength;
				}
			}
			if (type == ClipType::INSTRUMENT) {
				newPlayPos += repeatCount * loopLength;
			}
			newClip->setPos(modelStack, newPlayPos, true);
			newClip->resumePlayback(modelStack, false); // Don't sound

			if (type == ClipType::AUDIO) {
				((AudioClip*)newClip)->voiceSample = ((AudioClip*)this)->voiceSample;
				((AudioClip*)this)->voiceSample = nullptr;
			}

			newClip->activeIfNoSolo = false; // And now, we want it to actually be false
			newClip->beingRecordedFromClip = this;
			output->setActiveClip(modelStack, PgmChangeSend::NEVER);
		}

		return true;
	}

	return false;
}

void Clip::incrementPos(ModelStackWithTimelineCounter* modelStack, int32_t numTicks) {
	if (currentlyPlayingReversed) {
		numTicks = -numTicks;
	}
	lastProcessedPos += numTicks;
}
void Clip::setupOverdubInPlace(OverDubType type) {
	originalLength = loopLength;
	armState = ArmState::ON_TO_RECORD;
	// This is used to indicate a cloned overdub clip that doesn't have anything in it, not overdub in place
	isPendingOverdub = false;
	overdubNature = type;
}
