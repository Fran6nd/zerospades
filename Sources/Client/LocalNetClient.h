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

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "INetClient.h"
#include <Core/Math.h>
#include <Core/RefCountedObject.h>
#include <Core/TMPUtils.h>

namespace spades {
	namespace client {
		class Client;
		class FontManager;
		class GameMap;
		class IRenderer;
		class LocalNetClient;
		class Grenade;
		class Player;
		class World;

		/**
		 * What a local game starts from: the map and the few things a server would
		 * have announced with it. Whoever starts one (the tutorial, a map editor)
		 * fills this in and hands it to `Client`.
		 */
		struct LocalGameSetup {
			/** The map to load, a path in the game's file systems or one on disk.
			 * Empty for a flat stretch of ground. */
			std::string mapPath;

			IntVector3 fogColor = MakeIntVector3(128, 232, 255);
			std::array<std::string, 2> teamNames = {{"Blue", "Green"}};
			std::array<IntVector3, 2> teamColors = {
			  {MakeIntVector3(0, 0, 255), MakeIntVector3(0, 255, 0)}};

			/** The team the player joins as the game starts: `0` or `1`, `255` to
			 * spectate, or `-1` to be asked. */
			int joinTeam = -1;
			WeaponType weapon = RIFLE_WEAPON;

			/** Where the player's feet land, or the top of the map's centre when
			 * not given. */
			stmp::optional<Vector3> spawn;
			/** The way the player looks as they spawn. */
			Vector3 facing = MakeVector3(1.0F, 0.0F, 0.0F);

			/** Seconds a dead player waits before coming back. */
			int respawnDelay = 2;

			/** Whether players joining a team are announced, as on a server. A game
			 * that fills its map with dummies has nothing to announce. */
			bool announcePlayers = true;

			/**
			 * Makes the peer that runs the game, for a game that needs more than
			 * the plain one: its own map, its own rules, its own HUD. Empty for a
			 * plain `LocalNetClient`.
			 */
			std::function<std::unique_ptr<LocalNetClient>(Client&, const LocalGameSetup&)>
			  makePeer;
		};

		/**
		 * The peer of a game nobody else is in. Where `NetClient` forwards what the
		 * player does to a server and applies what comes back, this answers by
		 * itself: it loads the map, spawns the player, and settles blocks, reloads,
		 * hits and grenades the way a server would. There is no server and no
		 * socket behind it.
		 *
		 * It is the common ground of everything played alone. The tutorial and a
		 * map editor each start one from a `LocalGameSetup`, and take what they
		 * need further through the virtual hooks at the bottom.
		 */
		class LocalNetClient : public INetClient {
		public:
			LocalNetClient(Client&, LocalGameSetup);
			~LocalNetClient() override;

			const LocalGameSetup& GetSetup() const { return setup; }

			/**
			 * Puts a player nobody controls in the world: a target, or someone to
			 * aim a menu at. It stands where it is put, takes hits, dies and comes
			 * back.
			 *
			 * @return its player id, or `-1` when there is no world yet or no slot.
			 */
			int AddDummy(int team, Vector3 feet, Vector3 facing, const std::string& name,
						 WeaponType weapon = RIFLE_WEAPON);

			/** Called by `Client` as a grenade goes off, which is when a server
			 * would have dug its crater and hurt who stood near. */
			void GrenadeExploded(const Grenade&);

			// ── What `Client` offers the game first ─────────────────────────
			/** A key or button, before the client acts on it. Return `true` to
			 * keep it from the client. */
			virtual bool KeyEvent(const std::string& name, bool down) { return false; }
			/** The mouse as it moved while the player was looking around, before
			 * sensitivity and inversion are applied. */
			virtual void MouseMoved(float dx, float dy) {}
			/** Drawn over the player's HUD. */
			virtual void DrawHud(IRenderer&, FontManager&) {}

			// ── INetClient ──────────────────────────────────────────────────
			NetClientStatus GetStatus() override { return status; }
			std::string GetStatusString() override { return statusString; }
			float GetMapReceivingProgress() override { return 1.0F; }
			const std::shared_ptr<GameProperties>& GetGameProperties() override {
				return properties;
			}

			void DoEvents(float dt) override;

			int GetPing() override { return 0; }
			float GetPacketLoss() override { return 0.0F; }
			float GetPacketThrottle() override { return 0.0F; }
			double GetDownlinkBps() override { return 0.0; }
			double GetUplinkBps() override { return 0.0; }

			void Disconnect() override { status = NetClientStatusNotConnected; }

			void SendJoin(int team, WeaponType, std::string name, int score) override;
			// The player's own movement and aim are already simulated by `World`,
			// and there is nobody to tell.
			void SendPosition(Vector3) override {}
			void SendOrientation(Vector3) override {}
			void SendPlayerInput(PlayerInput) override;
			void SendWeaponInput(WeaponInput) override;
			void SendHit(int targetPlayerId, HitType) override;
			// `Player` adds its own grenade to the world as it throws it.
			void SendGrenade(const Grenade&) override {}
			void SendTool() override {}
			void SendHeldBlockColor() override {}
			void SendBlockAction(IntVector3, BlockActionType) override;
			void SendBlockLine(IntVector3 v1, IntVector3 v2) override;
			void SendChat(std::string, bool global) override;
			void SendChatUTF8(const std::string&, bool global) override;
			void SendReload() override;
			void SendTeamChange(int team) override;
			void SendWeaponChange(WeaponType) override;
			void SendTeamplayPing(Vector3, const std::string&) override;

			bool ServerReportsDamage() const override { return false; }
			void SendFlashlight(bool) override {}
			const FlashlightBeams& GetFlashlightBeams() override { return flashlightBeams; }
			stmp::optional<TimeOfDay> GetTimeOfDay() override { return {}; }

		protected:
			// ── Hooks ───────────────────────────────────────────────────────
			// Each is called after the peer has settled the event itself.

			/** The world exists and the player has been let in, but may not have
			 * spawned yet. */
			virtual void GameStarted() {}
			/** A player, dummies included, has (re)spawned. */
			virtual void PlayerSpawned(Player&) {}
			/** A player, dummies included, has died. */
			virtual void PlayerKilled(Player& victim, Player& killer, KillType) {}
			/** The player has placed or removed blocks. */
			virtual void BlocksChanged(const std::vector<IntVector3>& cells, bool created) {}
			/** The player has said something in chat. Return `true` to keep the
			 * line out of the chat window. */
			virtual bool ChatSent(const std::string&, bool global) { return false; }
			/** Once a frame, after the peer's own work. */
			virtual void Update(float dt) {}
			/** The player has hit someone, friend or foe, hurt or not. */
			virtual void HitScored(Player& target, HitType) {}
			/** A grenade has gone off there. */
			virtual void GrenadeWentOff(const Grenade&) {}
			/** The player has pinged a place, by the key or from the quick menu. */
			virtual void Pinged(Vector3 position, const std::string& reason) {}
			/** Whether a block may be removed, by a tool, a shot or a grenade. A
			 * game with walls it relies on says no for those. */
			virtual bool CanDestroyBlock(const IntVector3&) { return true; }
			/** The player tried to remove blocks and `CanDestroyBlock` kept every
			 * one of them standing. */
			virtual void DestroyRefused(Player&, IntVector3 position) {}
			/** The player has started reloading. */
			virtual void ReloadStarted() {}
			/** What the player is holding down, as the client reports it: every
			 * frame, changed or not. */
			virtual void PlayerInputSent(PlayerInput) {}
			virtual void WeaponInputSent(WeaponInput) {}
			/** Whether a block may be laid there. */
			virtual bool CanCreateBlock(const IntVector3&) { return true; }
			/** Whether the player may move to that team (`255` to spectate). */
			virtual bool CanChangeTeam(int team) { return true; }
			/** Whether the player may take that weapon. */
			virtual bool CanChangeWeapon(WeaponType) { return true; }

			/** The map the game is played on. The default loads `setup.mapPath`,
			 * or makes flat ground when it is empty. */
			virtual Handle<GameMap> LoadMap();

			Client& GetClient() { return client; }
			World* GetWorld();
			/** The local player, when there is one in the world. */
			stmp::optional<Player&> GetLocalPlayer();
			int GetLocalPlayerId() const { return kLocalPlayerId; }
			bool IsDummy(int playerId) const;

			/** Where the player comes back from now on. */
			void SetSpawn(Vector3 feet) { setup.spawn = feet; }
			/** Stands a dummy somewhere else, at once. */
			void MoveDummy(int playerId, Vector3 feet);
			/** Fills the player's health, ammunition, grenades and blocks. */
			void RestockLocalPlayer();
			void Hurt(int victimId, int attackerId, int damage, KillType, Vector3 source);
			void Kill(int victimId, int attackerId, KillType);

		private:
			static constexpr int kLocalPlayerId = 0;

			/** What the peer remembers of a player between two lives. */
			struct Slot {
				bool used = false;
				bool dummy = false;
				int team = 0;
				WeaponType weapon = RIFLE_WEAPON;
				Vector3 feet = {0.0F, 0.0F, 0.0F};
				Vector3 facing = {1.0F, 0.0F, 0.0F};
				int health = 100;
				/** World time the player comes back at, or negative while alive. */
				float respawnAt = -1.0F;
			};

			Client& client;
			LocalGameSetup setup;
			NetClientStatus status = NetClientStatusConnecting;
			std::string statusString;
			std::shared_ptr<GameProperties> properties;
			FlashlightBeams flashlightBeams;
			std::vector<Slot> slots;

			bool started = false;
			/** World time the reload under way lands at, or negative when none is. */
			float reloadAt = -1.0F;

			void Start();
			Vector3 DefaultSpawn();

			void Spawn(int playerId);
			void UpdateReload();
			void Ping(Vector3 position, const std::string& reason);
		};
	} // namespace client
} // namespace spades
