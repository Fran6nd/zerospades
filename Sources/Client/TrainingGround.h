/*
 Copyright (c) 2026 Francois ND
 based on code of OpenSpades (c) yvt 2013.

 This file is part of ZeroSpades, a fork of OpenSpades.

 ZeroSpades is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 ZeroSpades is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with ZeroSpades.	 If not, see <http://www.gnu.org/licenses/>.

 */

#pragma once

#include "LocalNetClient.h"

namespace spades {
	namespace client {
		/**
		 * The two ways onto the training ground, a map built in code and played
		 * alone. They share the map: the tutorial walks the player along it one
		 * step at a time and ends on the range, and the range starts there with
		 * nothing to be told.
		 */
		enum class TrainingMode {
			/** Sets up the controls and teaches the tools, step by step. */
			Tutorial,
			/** Targets to shoot at, for as long as the player likes. */
			Range
		};

		/** What `Client` needs to start a game on the training ground. */
		LocalGameSetup MakeTrainingSetup(TrainingMode);
	} // namespace client
} // namespace spades
