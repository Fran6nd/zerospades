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

#include <algorithm>
#include <cstdio>

#include "LocalNetClient.h"

#include "Client.h"
#include "GameMap.h"
#include "GameProperties.h"
#include "Grenade.h"
#include "Player.h"
#include "TCGameMode.h"
#include "Teamplay.h"
#include "Weapon.h"
#include "World.h"
#include <Core/Debug.h>
#include <Core/Exception.h>
#include <Core/FileManager.h>
#include <Core/IStream.h>
#include <Core/Settings.h>
#include <Core/StdStream.h>

SPADES_SETTING(cg_defaultBlockColorR);
SPADES_SETTING(cg_defaultBlockColorG);
SPADES_SETTING(cg_defaultBlockColorB);

namespace spades {
	namespace client {
		namespace {
			// What a server takes off for a spade swing.
			constexpr int kMeleeDamage = 80;
			constexpr int kSpectatorTeam = 255;

			bool IsPlayingTeam(int team) { return team == 0 || team == 1; }

			/** A flat stretch of grass over one layer of rock, for a game that names
			 * no map. */
			Handle<GameMap> MakeFlatMap() {
				Handle<GameMap> map = Handle<GameMap>::New();
				const uint32_t grass = 0x3C | (0x8C << 8) | (0x46 << 16) | (100UL << 24);
				const uint32_t rock = 0x60 | (0x60 << 8) | (0x60 << 16) | (100UL << 24);
				for (int x = 0; x < map->Width(); x++) {
					for (int y = 0; y < map->Height(); y++) {
						map->Set(x, y, map->Depth() - 1, true, rock, true);
						map->Set(x, y, map->Depth() - 2, true, rock, true);
						map->Set(x, y, map->Depth() - 3, true, grass, true);
					}
				}
				return map;
			}
		} // namespace

		LocalNetClient::LocalNetClient(Client& c, LocalGameSetup s)
			: client(c),
			  setup(std::move(s)),
			  statusString("Loading the map"),
			  properties(std::make_shared<GameProperties>(ProtocolVersion::v075)) {
			SPADES_MARK_FUNCTION();
			slots.resize(static_cast<size_t>(properties->GetMaxNumPlayerSlots()));
		}

		LocalNetClient::~LocalNetClient() { SPADES_MARK_FUNCTION(); }

		World* LocalNetClient::GetWorld() { return client.GetWorld(); }

		stmp::optional<Player&> LocalNetClient::GetLocalPlayer() {
			World* world = GetWorld();
			return world ? world->GetPlayer(kLocalPlayerId) : stmp::optional<Player&>();
		}

		bool LocalNetClient::IsDummy(int playerId) const {
			return playerId >= 0 && playerId < static_cast<int>(slots.size()) &&
				   slots[static_cast<size_t>(playerId)].used &&
				   slots[static_cast<size_t>(playerId)].dummy;
		}

		void LocalNetClient::MoveDummy(int playerId, Vector3 feet) {
			if (!IsDummy(playerId))
				return;
			slots[static_cast<size_t>(playerId)].feet = feet;
			auto player = GetWorld()->GetPlayer(playerId);
			if (player && player->IsAlive()) {
				feet.z -= 2.4F;
				player->SetPosition(feet);
			}
		}

		void LocalNetClient::RestockLocalPlayer() {
			auto player = GetLocalPlayer();
			if (!player || !player->IsAlive())
				return;
			slots[kLocalPlayerId].health = 100;
			// A reload under way is left to finish: it finds the clip full, loads
			// nothing, and that ends it on the client too.
			player->Restock();
		}

		void LocalNetClient::SendPlayerInput(PlayerInput input) { PlayerInputSent(input); }
		void LocalNetClient::SendWeaponInput(WeaponInput input) { WeaponInputSent(input); }

		Handle<GameMap> LocalNetClient::LoadMap() {
			SPADES_MARK_FUNCTION();

			if (setup.mapPath.empty())
				return MakeFlatMap();

			// A path in the game's file systems first: that is where a map shipped
			// with the game or with a mod lives. Otherwise a file on disk, which is
			// what an editor opens.
			if (FileManager::FileExists(setup.mapPath.c_str())) {
				auto stream = FileManager::OpenForReading(setup.mapPath.c_str());
				return Handle<GameMap>{GameMap::Load(stream.get()), false};
			}

			FILE* f = std::fopen(setup.mapPath.c_str(), "rb");
			if (!f)
				SPRaise("Cannot open the map '%s'", setup.mapPath.c_str());
			StdStream stream(f, true);
			return Handle<GameMap>{GameMap::Load(&stream), false};
		}

		Vector3 LocalNetClient::DefaultSpawn() {
			const auto& map = GetWorld()->GetMap();
			int x = map->Width() / 2;
			int y = map->Height() / 2;
			return MakeVector3(x + 0.5F, y + 0.5F, static_cast<float>(map->GetTop(x, y)));
		}

		void LocalNetClient::Start() {
			SPADES_MARK_FUNCTION();

			Handle<GameMap> map = LoadMap();

			World* w = new World(properties);
			w->SetMap(map);
			client.SetWorld(w);

			for (size_t i = 0; i < 2; i++) {
				World::Team& team = w->GetTeam(static_cast<int>(i));
				team.name = setup.teamNames[i];
				team.color = setup.teamColors[i];
			}
			w->SetFogColor(setup.fogColor);
			w->SetLocalPlayerIndex(kLocalPlayerId);

			// A game mode with nothing to capture: the client needs one to draw its
			// HUD, and a game played alone has no objective of its own.
			w->SetMode(stmp::make_unique<TCGameMode>(*w));

			// Pinging is the server's to allow, and here that is this peer. North is
			// up the map, as on a server with no opinion.
			client.TeamplayConfigured(Teamplay::FeaturePing, 0.0F, -1.0F);

			status = NetClientStatusConnected;
			statusString = "Playing";
			started = true;

			client.JoinedGame();
			GameStarted();

			if (setup.joinTeam >= 0)
				SendJoin(setup.joinTeam, setup.weapon, client.GetPlayerName(), 0);
		}

		void LocalNetClient::DoEvents(float dt) {
			SPADES_MARK_FUNCTION();

			if (status == NetClientStatusNotConnected)
				return;

			if (!started) {
				try {
					Start();
				} catch (...) {
					// Nothing to fall back on: let `Client` report it and leave.
					status = NetClientStatusNotConnected;
					throw;
				}
				return;
			}

			World* world = GetWorld();
			if (!world)
				return;

			UpdateReload();

			float now = world->GetTime();
			for (size_t i = 0; i < slots.size(); i++) {
				Slot& slot = slots[i];
				if (slot.used && slot.respawnAt >= 0.0F && now >= slot.respawnAt)
					Spawn(static_cast<int>(i));
			}

			Update(dt);
		}

		// ── Players ─────────────────────────────────────────────────────────

		void LocalNetClient::Spawn(int playerId) {
			SPADES_MARK_FUNCTION();

			World* world = GetWorld();
			if (!world)
				return;

			Slot& slot = slots[static_cast<size_t>(playerId)];
			bool isLocal = playerId == kLocalPlayerId;
			// The player comes back where the game last said to, which may have
			// moved since they joined.
			if (isLocal) {
				slot.feet = setup.spawn ? *setup.spawn : DefaultSpawn();
				slot.facing = setup.facing;
			}
			bool hadPlayer = static_cast<bool>(world->GetPlayer(playerId));

			auto p = stmp::make_unique<Player>(*world, playerId, slot.weapon, slot.team);
			// A player's position is that of its eyes, which stand this far above
			// the block its feet are on.
			Vector3 pos = slot.feet;
			pos.z -= 2.4F;
			p->SetPosition(pos);
			p->SetOrientation(slot.facing);
			world->SetPlayer(playerId, std::move(p));

			slot.health = 100;
			slot.respawnAt = -1.0F;

			Player& player = world->GetPlayer(playerId).value();

			if (isLocal) {
				reloadAt = -1.0F;
				client.LocalPlayerCreated();

				IntVector3 blockColor;
				blockColor.x = Clamp((int)cg_defaultBlockColorR, 0, 255);
				blockColor.y = Clamp((int)cg_defaultBlockColorG, 0, 255);
				blockColor.z = Clamp((int)cg_defaultBlockColorB, 0, 255);
				player.SetHeldBlockColor(blockColor);
			}

			if (!hadPlayer && setup.announcePlayers)
				client.PlayerJoinedTeam(player);
			client.PlayerSpawned(player);

			SPLog("Local game: player %d spawned in team %d at (%.1f, %.1f, %.1f)", playerId,
				  slot.team, slot.feet.x, slot.feet.y, slot.feet.z);

			PlayerSpawned(player);
		}

		int LocalNetClient::AddDummy(int team, Vector3 feet, Vector3 facing,
									 const std::string& name, WeaponType weapon) {
			SPADES_MARK_FUNCTION();

			World* world = GetWorld();
			if (!world)
				return -1;

			for (size_t i = kLocalPlayerId + 1; i < slots.size(); i++) {
				Slot& slot = slots[i];
				if (slot.used)
					continue;

				slot = Slot();
				slot.used = true;
				slot.dummy = true;
				slot.team = team;
				slot.weapon = weapon;
				slot.feet = feet;
				slot.facing = facing;

				int id = static_cast<int>(i);
				world->GetPlayerPersistent(id).name = name;
				Spawn(id);
				return id;
			}
			return -1;
		}

		void LocalNetClient::SendJoin(int team, WeaponType weapon, std::string name, int) {
			SPADES_MARK_FUNCTION();

			World* world = GetWorld();
			if (!world)
				return;

			Slot& slot = slots[kLocalPlayerId];
			slot.used = true;
			slot.dummy = false;
			slot.team = team;
			slot.weapon = weapon;
			slot.feet = setup.spawn ? *setup.spawn : DefaultSpawn();
			slot.facing = setup.facing;

			if (!name.empty())
				world->GetPlayerPersistent(kLocalPlayerId).name = name;

			Spawn(kLocalPlayerId);
		}

		void LocalNetClient::SendTeamChange(int team) {
			SPADES_MARK_FUNCTION();

			World* world = GetWorld();
			Slot& slot = slots[kLocalPlayerId];
			if (!world || !slot.used || slot.team == team || !CanChangeTeam(team))
				return;

			auto player = world->GetPlayer(kLocalPlayerId);
			bool wasPlaying = player && IsPlayingTeam(slot.team) && player->IsAlive();
			if (wasPlaying)
				client.PlayerLeaving(*player);

			slot.team = team;
			if (wasPlaying && IsPlayingTeam(team)) {
				// Switching sides costs a life, as it does on a server.
				Kill(kLocalPlayerId, kLocalPlayerId, KillTypeTeamChange);
			} else {
				// Into or out of the spectators: nobody dies of that. The player is
				// made again, in a slot the world believes was empty so that the
				// client announces the new team.
				world->SetPlayer(kLocalPlayerId, nullptr);
				Spawn(kLocalPlayerId);
			}
		}

		void LocalNetClient::SendWeaponChange(WeaponType weapon) {
			SPADES_MARK_FUNCTION();

			Slot& slot = slots[kLocalPlayerId];
			if (!slot.used || slot.weapon == weapon || !CanChangeWeapon(weapon))
				return;

			slot.weapon = weapon;

			World* world = GetWorld();
			auto player = world ? world->GetPlayer(kLocalPlayerId) : stmp::optional<Player&>();
			if (player && player->IsAlive() && IsPlayingTeam(slot.team))
				Kill(kLocalPlayerId, kLocalPlayerId, KillTypeClassChange);
		}

		// ── Damage ──────────────────────────────────────────────────────────

		void LocalNetClient::Kill(int victimId, int attackerId, KillType type) {
			SPADES_MARK_FUNCTION();

			World* world = GetWorld();
			auto victim = world->GetPlayer(victimId);
			auto killer = world->GetPlayer(attackerId);
			if (!victim || !victim->IsAlive())
				return;
			if (!killer) {
				killer = victim;
				attackerId = victimId;
			}

			Slot& slot = slots[static_cast<size_t>(victimId)];
			slot.health = 0;
			slot.respawnAt = world->GetTime() + static_cast<float>(setup.respawnDelay);
			if (victimId == kLocalPlayerId)
				reloadAt = -1.0F;

			victim->SetFlashlightOn(false);
			victim->KilledBy(type, *killer, setup.respawnDelay);
			if (attackerId != victimId)
				world->GetPlayerPersistent(attackerId).score++;

			PlayerKilled(*victim, *killer, type);
		}

		void LocalNetClient::Hurt(int victimId, int attackerId, int damage, KillType type,
								  Vector3 source) {
			SPADES_MARK_FUNCTION();

			World* world = GetWorld();
			auto victim = world->GetPlayer(victimId);
			Slot& slot = slots[static_cast<size_t>(victimId)];
			if (!victim || !victim->IsAlive() || !slot.used || damage <= 0)
				return;

			slot.health = std::max(0, slot.health - damage);
			if (slot.health == 0) {
				Kill(victimId, attackerId, type);
				return;
			}

			// Only the local player keeps its health in `Player`; everyone else's is
			// known to the server alone, which here is this peer.
			if (victimId == kLocalPlayerId)
				victim->SetHP(slot.health, HurtTypeWeapon, source);
		}

		void LocalNetClient::SendHit(int targetPlayerId, HitType type) {
			SPADES_MARK_FUNCTION();

			World* world = GetWorld();
			if (!world || targetPlayerId < 0 ||
				targetPlayerId >= static_cast<int>(slots.size()))
				return;

			auto attacker = world->GetPlayer(kLocalPlayerId);
			auto target = world->GetPlayer(targetPlayerId);
			if (!attacker || !target || !attacker->IsAlive())
				return;
			HitScored(*target, type);

			// No friendly fire, the default of a server.
			if (attacker->GetTeamId() == target->GetTeamId())
				return;

			int damage;
			KillType killType;
			if (type == HitTypeMelee) {
				damage = kMeleeDamage;
				killType = KillTypeMelee;
			} else {
				damage = attacker->GetWeapon().GetDamage(type);
				killType = type == HitTypeHead ? KillTypeHeadshot : KillTypeWeapon;
			}

			Hurt(targetPlayerId, kLocalPlayerId, damage, killType, attacker->GetEye());
		}

		void LocalNetClient::GrenadeExploded(const Grenade& grenade) {
			SPADES_MARK_FUNCTION();

			World* world = GetWorld();
			if (!world || !started)
				return;

			GrenadeWentOff(grenade);

			const auto& map = world->GetMap();
			Vector3 origin = grenade.GetPosition();
			IntVector3 centre = origin.Floor();

			// The crater: the block it went off in and those around it.
			std::vector<IntVector3> cells;
			for (int x = -1; x <= 1; x++)
			for (int y = -1; y <= 1; y++)
			for (int z = -1; z <= 1; z++) {
				IntVector3 c = MakeIntVector3(centre.x + x, centre.y + y, centre.z + z);
				if (map->IsValidBuildCoord(c) && map->IsSolid(c.x, c.y, c.z) && CanDestroyBlock(c))
					cells.push_back(c);
			}
			if (!cells.empty()) {
				std::vector<IntVector3> destroyed = cells;
				world->DestroyBlock(destroyed);
				client.GrenadeDestroyedBlock(centre);
				BlocksChanged(cells, false);
			}

			// Who it hurts: anyone near enough with nothing solid in between, the
			// thrower included, less the further away they stand.
			int ownerId = grenade.GetOwnerId();
			auto owner = world->GetPlayer(ownerId);
			for (size_t i = 0; i < slots.size(); i++) {
				int id = static_cast<int>(i);
				auto victim = world->GetPlayer(id);
				if (!slots[i].used || !victim || !victim->IsAlive() || victim->IsSpectator())
					continue;
				if (owner && id != ownerId && owner->GetTeamId() == victim->GetTeamId())
					continue;

				Vector3 diff = victim->GetEye() - origin;
				if (std::abs(diff.x) >= GRENADE_DAMAGE_RADIUS ||
					std::abs(diff.y) >= GRENADE_DAMAGE_RADIUS ||
					std::abs(diff.z) >= GRENADE_DAMAGE_RADIUS)
					continue;

				float distSq = diff.GetSquaredLength();
				if (distSq > 1.0E-4F) {
					float dist = std::sqrt(distSq);
					GameMap::RayCastResult ray =
					  map->CastRay2(origin, diff / dist, static_cast<int>(dist) * 3 + 8);
					if (ray.hit && !ray.startSolid &&
						(ray.hitPos - origin).GetSquaredLength() < distSq)
						continue;
				}

				int damage = distSq < 1.0F ? 100
										   : static_cast<int>(GRENADE_DAMAGE_SCALAR / distSq);
				Hurt(id, ownerId, std::min(damage, 100), KillTypeGrenade, origin);
			}
		}

		// ── Blocks ──────────────────────────────────────────────────────────

		void LocalNetClient::SendBlockAction(IntVector3 pos, BlockActionType type) {
			SPADES_MARK_FUNCTION();

			World* world = GetWorld();
			auto player = world ? world->GetPlayer(kLocalPlayerId) : stmp::optional<Player&>();
			if (!player)
				return;

			const auto& map = world->GetMap();
			std::vector<IntVector3> cells;

			if (type == BlockActionCreate) {
				if (!map->IsValidBuildCoord(pos) || map->IsSolid(pos.x, pos.y, pos.z) ||
					player->GetNumBlocks() <= 0 || !CanCreateBlock(pos))
					return;

				world->CreateBlock(pos, player->GetBlockColor());
				player->UseBlocks(1);
				client.RegisterPlacedBlocks(1);
				client.PlayerCreatedBlock(*player);

				cells.push_back(pos);
				BlocksChanged(cells, true);
				return;
			}

			if (type == BlockActionTool) {
				cells.push_back(pos);
			} else if (type == BlockActionDig) {
				for (int z = -1; z <= 1; z++)
					cells.push_back(MakeIntVector3(pos.x, pos.y, pos.z + z));
			} else {
				// A grenade's crater is dug as it goes off, not on request.
				return;
			}

			bool refused = false;
			cells.erase(std::remove_if(cells.begin(), cells.end(),
									   [&](const IntVector3& c) {
										   if (!map->IsValidMapCoord(c.x, c.y, c.z) ||
											   !map->IsSolid(c.x, c.y, c.z))
											   return true;
										   if (!CanDestroyBlock(c)) {
											   refused = true;
											   return true;
										   }
										   return false;
									   }),
						cells.end());
			if (cells.empty()) {
				if (refused)
					DestroyRefused(*player, pos);
				return;
			}

			std::vector<IntVector3> destroyed = cells;
			world->DestroyBlock(destroyed);

			if (type == BlockActionTool) {
				if (player->IsToolSpade())
					player->GotBlock();
				client.PlayerDestroyedBlockWithWeaponOrTool(pos);
			} else {
				client.PlayerDiggedBlock(pos);
			}

			BlocksChanged(cells, false);
		}

		void LocalNetClient::SendBlockLine(IntVector3 v1, IntVector3 v2) {
			SPADES_MARK_FUNCTION();

			World* world = GetWorld();
			auto player = world ? world->GetPlayer(kLocalPlayerId) : stmp::optional<Player&>();
			if (!player)
				return;

			const auto& map = world->GetMap();
			std::vector<IntVector3> line = world->CubeLine(v1, v2, 50);
			if (static_cast<int>(line.size()) > player->GetNumBlocks())
				return;

			std::vector<IntVector3> cells;
			for (const auto& c : line) {
				if (!map->IsValidBuildCoord(c) || map->IsSolid(c.x, c.y, c.z) || !CanCreateBlock(c))
					continue;
				world->CreateBlock(c, player->GetBlockColor());
				cells.push_back(c);
			}

			// The whole line is paid for, laid or not, as a server charges it.
			int blocks = static_cast<int>(line.size());
			player->UseBlocks(blocks);
			client.RegisterPlacedBlocks(blocks);
			client.PlayerCreatedBlock(*player);

			if (!cells.empty())
				BlocksChanged(cells, true);
		}

		// ── Reload ──────────────────────────────────────────────────────────

		void LocalNetClient::SendReload() {
			SPADES_MARK_FUNCTION();

			World* world = GetWorld();
			auto player = world ? world->GetPlayer(kLocalPlayerId) : stmp::optional<Player&>();
			if (!player || !player->IsAlive() || reloadAt >= 0.0F)
				return;

			Weapon& weapon = player->GetWeapon();
			if (!weapon.IsReloading())
				return;

			reloadAt = world->GetTime() + weapon.GetReloadTime();
			ReloadStarted();
		}

		void LocalNetClient::UpdateReload() {
			SPADES_MARK_FUNCTION();

			if (reloadAt < 0.0F)
				return;

			World* world = GetWorld();
			auto player = world->GetPlayer(kLocalPlayerId);
			if (!player || !player->IsAlive()) {
				reloadAt = -1.0F;
				return;
			}

			// A reload the player cut short (a shot, a tool switch) loads nothing.
			Weapon& weapon = player->GetWeapon();
			if (!weapon.IsReloading()) {
				reloadAt = -1.0F;
				return;
			}

			if (world->GetTime() < reloadAt)
				return;

			int ammo = weapon.GetAmmo();
			int stock = weapon.GetStock();
			// A magazine fills the clip in one go; a shotgun takes a shell at a time.
			int loaded = std::min(weapon.GetClipSize() - ammo, stock);
			if (weapon.IsReloadSlow())
				loaded = std::min(loaded, 1);
			ammo += loaded;
			stock -= loaded;

			float reloadTime = weapon.GetReloadTime();
			player->ReloadDone(ammo, stock);

			bool more = weapon.IsReloadSlow() && loaded > 0 && weapon.IsReloading() &&
						ammo < weapon.GetClipSize() && stock > 0;
			reloadAt = more ? reloadAt + reloadTime : -1.0F;
		}

		// ── Pings ───────────────────────────────────────────────────────────

		void LocalNetClient::SendTeamplayPing(Vector3 position, const std::string& reason) {
			Ping(position, reason);
		}

		void LocalNetClient::Ping(Vector3 position, const std::string& reason) {
			SPADES_MARK_FUNCTION();

			World* world = GetWorld();
			auto player = GetLocalPlayer();
			if (!world || !player || !player->IsAlive() ||
				!Teamplay::IsValidPingPosition(position))
				return;

			// Shown the way a server with no opinion would have it shown: in the
			// world and on the minimap, in the team's colour, for a few seconds.
			int team = player->GetTeamId();
			IntVector3 color = team == 0 || team == 1 ? world->GetTeam(team).color
													  : MakeIntVector3(255, 255, 255);
			client.TeamplayPingReceived(kLocalPlayerId, position, 6.0F,
										Teamplay::kDefaultSurfaces, color, reason);
			Pinged(position, reason);
		}

		// ── Chat ────────────────────────────────────────────────────────────

		void LocalNetClient::SendChat(std::string text, bool global) {
			SendChatUTF8(text, global);
		}

		void LocalNetClient::SendChatUTF8(const std::string& text, bool global) {
			SPADES_MARK_FUNCTION();

			if (ChatSent(text, global))
				return;

			// The quick menu marks a place by a chat command, as it would ask a
			// server to. It is answered here and never shown as chat; aimed at the
			// sky it names no place, and nothing is marked.
			static const std::string kPingCommand = "/pingmark";
			if (text.compare(0, kPingCommand.size(), kPingCommand) == 0) {
				Vector3 pos;
				int used = 0;
				if (std::sscanf(text.c_str() + kPingCommand.size(), " %f %f %f %n", &pos.x,
								&pos.y, &pos.z, &used) == 3)
					Ping(pos, text.substr(kPingCommand.size() + static_cast<size_t>(used)));
				return;
			}

			World* world = GetWorld();
			auto player = world ? world->GetPlayer(kLocalPlayerId) : stmp::optional<Player&>();
			if (player)
				client.PlayerSentChatMessage(*player, global, text);
		}
	} // namespace client
} // namespace spades
