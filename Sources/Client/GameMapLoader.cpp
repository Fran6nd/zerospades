/*
 Copyright (c) 2019 yvt

 This file is part of OpenSpades.

 OpenSpades is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 OpenSpades is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with OpenSpades.  If not, see <http://www.gnu.org/licenses/>.

 */

#include <algorithm>
#include <cstring>
#include <exception>
#include <string>

#include "GameMap.h"
#include "GameMapLoader.h"
#include <Core/Debug.h>
#include <Core/DeflateStream.h>
#include <Core/Exception.h>
#include <Core/IRunnable.h>
#include <Core/PipeStream.h>
#include <Core/Thread.h>
#include <ngmap/ngmap.h>

namespace spades {
	namespace client {

		namespace {
			/** The most compressed map data accepted; a 512x512x64 map takes a few MB at worst. */
			constexpr std::size_t kMaxNGMapSize = 64 * 1024 * 1024;

			/** Reads `head`, then the rest of `base`. */
			class PrefixedStream : public IStream {
				std::string head;
				std::size_t headPos = 0;
				IStream& base;

			public:
				PrefixedStream(std::string head, IStream& base) : head{std::move(head)}, base(base) {}

				int ReadByte() override {
					unsigned char c;
					return Read(&c, 1) == 1 ? c : -1;
				}

				std::size_t Read(void* out, std::size_t bytes) override {
					if (headPos == head.size())
						return base.Read(out, bytes);
					const std::size_t n = std::min(bytes, head.size() - headPos);
					std::memcpy(out, head.data() + headPos, n);
					headPos += n;
					return n == bytes ? n : n + base.Read(static_cast<char*>(out) + n, bytes - n);
				}
			};

			std::string ReadUpTo(IStream& stream, std::size_t bytes) {
				std::string out(bytes, '\0');
				std::size_t len = 0;
				while (len < bytes) {
					const std::size_t n = stream.Read(&out[len], bytes - len);
					if (n == 0)
						break;
					len += n;
				}
				out.resize(len);
				return out;
			}
		} // namespace

		struct GameMapLoader::Result {
			// The following fields are mutually exclusive.
			std::exception_ptr exceptionThrown;
			Handle<GameMap> gameMap;
		};

		struct GameMapLoader::Decoder : public IRunnable {
			GameMapLoader& parent;
			std::unique_ptr<IStream> rawDataReader;

			Decoder(GameMapLoader& parent, std::unique_ptr<IStream> rawDataReader)
			    : parent{parent}, rawDataReader{std::move(rawDataReader)} {}

			void Run() override {
				SPADES_MARK_FUNCTION();

				auto result = stmp::make_unique<Result>();

				try {
					GameMap* gameMapPtr;

					// The data is a zlib stream of VXL or, from a server that knows we read it
					// (`ExtensionTypeNGMap`), an ngmap. The first bytes tell which.
					std::string head = ReadUpTo(*rawDataReader, 4);
					if (ngmap_version(reinterpret_cast<const uint8_t*>(head.data()), head.size()) ==
					    NGMAP_VERSION_ZSTD) {
						// Decoded in one go once it has all arrived: a map takes some 30 ms
						std::string data = std::move(head);
						for (;;) {
							const std::string more = ReadUpTo(*rawDataReader, 65536);
							if (more.empty())
								break;
							if (data.size() + more.size() > kMaxNGMapSize)
								SPRaise("The map data is too large");
							data += more;
						}
						gameMapPtr = GameMap::LoadNGMap(data);
						HandleProgress(GameMap::DefaultWidth * GameMap::DefaultHeight);
					} else {
						PrefixedStream raw{std::move(head), *rawDataReader};
						DeflateStream inflate(&raw, CompressModeDecompress, false);

						gameMapPtr =
						  GameMap::Load(&inflate, [this](int x) { HandleProgress(x); });
					}

					result->gameMap = Handle<GameMap>{gameMapPtr, false};
				} catch (...) {
					// Capture the current exception
					result->exceptionThrown = std::current_exception();
				}

				// Send back the result
				parent.resultCell.store(std::move(result));
			}

			void HandleProgress(int numColumnsLoaded) {
				parent.progressCell.store(numColumnsLoaded);
			}
		};

		GameMapLoader::GameMapLoader() : progressCell{0} {
			SPADES_MARK_FUNCTION();

			auto pipe = CreatePipeStream();

			rawDataWriter = std::move(std::get<0>(pipe));
			auto rawDataReader = std::move(std::get<1>(pipe));

			decodingThreadRunnable = stmp::make_unique<Decoder>(*this, std::move(rawDataReader));

			decodingThread = stmp::make_unique<Thread>(&*decodingThreadRunnable);
			decodingThread->Start();
		}

		GameMapLoader::~GameMapLoader() {
			SPADES_MARK_FUNCTION();

			// Hang up the writer. This causes the decoder thread to exit gracefully.
			rawDataWriter.reset();

			decodingThread->Join();
			decodingThread.reset();
		}

		void GameMapLoader::AddRawChunk(const char* bytes, std::size_t numBytes) {
			SPADES_MARK_FUNCTION();

			if (!rawDataWriter)
				SPRaise("The raw data channel is already closed.");
			rawDataWriter->Write(bytes, numBytes);
		}

		void GameMapLoader::MarkEOF() {
			SPADES_MARK_FUNCTION();

			if (!rawDataWriter)
				SPRaise("The raw data channel is already closed.");
			rawDataWriter.reset();
		}

		bool GameMapLoader::IsComplete() const { return resultCell.operator bool(); }

		void GameMapLoader::WaitComplete() {
			SPADES_MARK_FUNCTION();

			decodingThread->Join();

			SPAssert(IsComplete());
		}

		float GameMapLoader::GetProgress() {
			return static_cast<float>(progressCell.load(std::memory_order_relaxed)) / (512 * 512);
		}

		Handle<GameMap> GameMapLoader::TakeGameMap() {
			SPADES_MARK_FUNCTION();

			SPAssert(IsComplete());

			std::unique_ptr<Result> result = resultCell.take();
			SPAssert(result);

			if (result->gameMap) {
				return std::move(result->gameMap);
			} else {
				std::rethrow_exception(result->exceptionThrown);
			}
		}

	} // namespace client
} // namespace spades