#include "effects/deverb.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace sea::effects {

	namespace {

		constexpr double kBlockDuration = 0.005;  // Seconds. Resolution of the level envelope.
		constexpr double kFadeHoldDuration = 0.02;  // Seconds below the fade threshold before the fade starts
		constexpr double kRepeatGap = 6.0;  // dB below the repeat level. Level must fall this far between two shots.
		constexpr double kDecayFloor = 96.0;  // dB. 16-bit noise floor. The sound ends where the decay gets here.
		constexpr double kEndFadeDuration = 0.005;  // Seconds. Linear fade before the end against clicks.
		constexpr double kFullScale = 32768.0;

		double DecibelsToGain(double decibels) {
			return std::pow(10.0, decibels / 20.0);
		}

		double GainToDecibels(double gain) {
			return 20.0 * std::log10(gain);
		}

		std::size_t SecondsToFrames(double seconds, double sampleRate) {
			return static_cast<std::size_t>(seconds * sampleRate);
		}

		// Returns the frame with the largest sample magnitude.
		std::size_t FindPeakFrame(const std::int16_t* samples, std::size_t numberOfFrames, unsigned numberOfChannels, int& peak) {
			const std::size_t numberOfSamples = numberOfFrames * numberOfChannels;
			std::size_t peakIndex = 0;
			peak = 0;

			for (std::size_t index = 0; index < numberOfSamples; ++index) {
				const int magnitude = std::abs(static_cast<int>(samples[index]));

				if (magnitude > peak) {
					peak = magnitude;
					peakIndex = index;
				}
			}

			return peakIndex / numberOfChannels;
		}

		// Returns the largest sample magnitude in each block of frames.
		std::vector<int> MeasureBlockPeaks(const std::int16_t* samples, std::size_t numberOfFrames, unsigned numberOfChannels, std::size_t blockFrames) {
			std::vector<int> blockPeaks((numberOfFrames + blockFrames - 1) / blockFrames, 0);

			for (std::size_t block = 0; block < blockPeaks.size(); ++block) {
				const std::size_t firstSample = block * blockFrames * numberOfChannels;
				const std::size_t endSample = std::min(numberOfFrames, (block + 1) * blockFrames) * numberOfChannels;
				int blockPeak = 0;

				for (std::size_t index = firstSample; index < endSample; ++index) {
					blockPeak = std::max(blockPeak, std::abs(static_cast<int>(samples[index])));
				}

				blockPeaks[block] = blockPeak;
			}

			return blockPeaks;
		}

		// Returns the first block after the peak from which the level stays below the limit.
		// Returns the number of blocks if there is none.
		std::size_t FindFadeStartBlock(const std::vector<int>& blockPeaks, std::size_t peakBlock, double limit, std::size_t holdBlocks) {
			for (std::size_t block = peakBlock + 1; block < blockPeaks.size(); ++block) {
				const std::size_t holdEnd = std::min(blockPeaks.size(), block + holdBlocks + 1);
				bool staysBelow = true;

				for (std::size_t heldBlock = block; heldBlock < holdEnd; ++heldBlock) {
					if (blockPeaks[heldBlock] >= limit) {
						staysBelow = false;
						break;
					}
				}

				if (staysBelow) {
					return block;
				}
			}

			return blockPeaks.size();
		}

		// Returns the first block that rises above the repeat limit after a gap.
		// Returns the number of blocks if there is none.
		std::size_t FindRepeatBlock(const std::vector<int>& blockPeaks, std::size_t startBlock, double repeatLimit, double gapLimit) {
			bool hasGap = false;

			for (std::size_t block = startBlock; block < blockPeaks.size(); ++block) {
				if (blockPeaks[block] < gapLimit) {
					hasGap = true;
				} else if (hasGap && blockPeaks[block] >= repeatLimit) {
					return block;
				}
			}

			return blockPeaks.size();
		}

		// Applies an exponential decay between two frames and silences all frames after.
		void ApplyDecay(std::int16_t* samples, std::size_t numberOfFrames, unsigned numberOfChannels, double sampleRate, std::size_t fadeStartFrame, std::size_t endFrame, double decayRate) {
			const double gainStep = DecibelsToGain(-decayRate / sampleRate);
			const std::size_t endFadeFrames = std::min(SecondsToFrames(kEndFadeDuration, sampleRate), endFrame - fadeStartFrame);
			const std::size_t endFadeStartFrame = endFrame - endFadeFrames;
			double gain = 1.0;

			for (std::size_t frame = fadeStartFrame; frame < endFrame; ++frame) {
				double frameGain = gain;

				// If close to the end frame, a short linear fade avoids clicks.
				if (frame >= endFadeStartFrame) {
					frameGain *= static_cast<double>(endFrame - frame) / static_cast<double>(endFadeFrames);
				}

				std::int16_t* frameSamples = samples + frame * numberOfChannels;

				for (unsigned channel = 0; channel < numberOfChannels; ++channel) {
					frameSamples[channel] = static_cast<std::int16_t>(std::lround(frameSamples[channel] * frameGain));
				}

				gain *= gainStep;
			}

			std::fill(samples + endFrame * numberOfChannels, samples + numberOfFrames * numberOfChannels, std::int16_t{0});
		}

	}

	// Removes the reverb tail of a single gunshot in place.
	// Returns a report. Samples stay unchanged unless the result is `Applied`.
	DeverbReport ApplyDeverb(std::int16_t* samples, std::size_t numberOfFrames, unsigned numberOfChannels, double sampleRate, const DeverbParameters& parameters) {
		DeverbReport report;

		if (numberOfFrames == 0 || numberOfChannels == 0) {
			return report;
		}

		int peak = 0;
		report.peakFrame = FindPeakFrame(samples, numberOfFrames, numberOfChannels, peak);

		if (peak == 0) {
			return report;
		}

		report.peakLevel = GainToDecibels(peak / kFullScale);

		const std::size_t keepFrames = std::max<std::size_t>(1, static_cast<std::size_t>(numberOfFrames * parameters.keepFraction));

		if (report.peakFrame >= keepFrames) {
			report.result = DeverbResult::LatePeak;

			return report;
		}

		const std::size_t blockFrames = std::max<std::size_t>(1, SecondsToFrames(kBlockDuration, sampleRate));
		const std::size_t holdBlocks = SecondsToFrames(kFadeHoldDuration, sampleRate) / blockFrames;
		const std::vector<int> blockPeaks = MeasureBlockPeaks(samples, numberOfFrames, numberOfChannels, blockFrames);

		const double fadeLimit = peak * DecibelsToGain(-parameters.fadeThreshold);
		const std::size_t fadeStartBlock = FindFadeStartBlock(blockPeaks, report.peakFrame / blockFrames, fadeLimit, holdBlocks);
		const std::size_t maxFadeStartFrame = report.peakFrame + SecondsToFrames(parameters.maxFadeDelay, sampleRate);

		// Fade starts once the level stays below the fade threshold, at the latest after the max fade delay.
		report.fadeStartFrame = std::min({fadeStartBlock * blockFrames, maxFadeStartFrame, keepFrames - 1});

		const double repeatLimit = peak * DecibelsToGain(-parameters.repeatLevel);
		const double gapLimit = peak * DecibelsToGain(-(parameters.repeatLevel + kRepeatGap));
		const std::size_t repeatBlock = FindRepeatBlock(blockPeaks, report.fadeStartFrame / blockFrames, repeatLimit, gapLimit);

		if (repeatBlock < blockPeaks.size()) {
			report.result = DeverbResult::RepeatedPeak;
			report.repeatFrame = repeatBlock * blockFrames;
			report.repeatLevel = GainToDecibels(blockPeaks[repeatBlock] / static_cast<double>(peak));

			return report;
		}

		const std::size_t decayFrames = SecondsToFrames(kDecayFloor / parameters.decayRate, sampleRate);
		report.endFrame = std::min(keepFrames, report.fadeStartFrame + std::max<std::size_t>(1, decayFrames));

		ApplyDecay(samples, numberOfFrames, numberOfChannels, sampleRate, report.fadeStartFrame, report.endFrame, parameters.decayRate);
		report.result = DeverbResult::Applied;

		return report;
	}

}
