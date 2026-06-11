# MiningBots 

Server API for miningbots

## Games [/games]

### List All Games [GET]

+ Response 200 (application/json)

        [
            {
                "game_id": 1477870032,
                "game_status": "kNotStarted",
                "current_players": 0,
                "max_players": 2,
                "game_name": "Test Game 1"
            }
        ]

## Map Config [/map_config]

### Get Map Config [GET]

+ GameId (application/json)

        1477870032

+ Response 200 (application/json)

        {
            "max_x": 50,
            "max_y": 50,
            "min_players_to_start_game": 1,
            "max_players": 4,
            "max_bot_energy": 1000,
            "energy_recharge_interval": 640000,
            "energy_recharge_per_interval": 200,
            "action_scan_interval": 64000,
            "action_scan_energy": 400,
            "action_scan_radius": 2,
            "action_scan_max_distance": 10,
            "action_mine_max_distance": 1,
            "action_transfer_interval": 128000,
            "action_transfer_energy_per_interval": 100,
            "action_transfer_amount_per_interval": 60,
            "action_transfer_max_distance": 1,
            "action_buildbot_interval": 1024000,
            "action_buildbot_energy": 1000,
            "action_explode_interval": 32000,
            "action_explode_minimum_energy": 200,
            "action_explode_energy_per_radius": 300,
            "tick_interval": 32,
            "terrain_configs": [
                {
                    "name": "Grasslands",
                    "move_interval": 200000,
                    "move_energy_per_interval": 40
                },
                {
                    "name": "Hills",
                    "move_interval": 200000,
                    "move_energy_per_interval": 80
                },
                {
                    "name": "Mountains",
                    "move_interval": 200000,
                    "move_energy_per_interval": 120
                }
            ],
            "resource_configs": [
                {
                    "name": "Granite",
                    "mine_interval": 400000,
                    "mine_energy_per_interval": 200,
                    "mine_amount_per_interval": 20,
                    "rarity": 0.7,
                    "mine_tier": 1
                },
                {
                    "name": "Vibranium",
                    "mine_interval": 400000,
                    "mine_energy_per_interval": 200,
                    "mine_amount_per_interval": 20,
                    "rarity": 0.2,
                    "mine_tier": 1
                },
                {
                    "name": "Adamantite",
                    "mine_interval": 800000,
                    "mine_energy_per_interval": 400,
                    "mine_amount_per_interval": 20,
                    "rarity": 0.2,
                    "mine_tier": 1
                },
                {
                    "name": "Unobtanium",
                    "mine_interval": 400000,
                    "mine_energy_per_interval": 200,
                    "mine_amount_per_interval": 20,
                    "rarity": 0.1,
                    "mine_tier": 1
                },
                {
                    "name": "Copper",
                    "mine_interval": 400000,
                    "mine_energy_per_interval": 200,
                    "mine_amount_per_interval": 20,
                    "rarity": 0.3,
                    "mine_tier": 1
                },
                {
                    "name": "Silicon",
                    "mine_interval": 800000,
                    "mine_energy_per_interval": 400,
                    "mine_amount_per_interval": 20,
                    "rarity": 0.3,
                    "mine_tier": 2
                },
                { "name": "Steel",        "mine_interval": 0, "mine_energy_per_interval": 0, "mine_amount_per_interval": 0, "rarity": 0, "mine_tier": 0 },
                { "name": "Circuit",      "mine_interval": 0, "mine_energy_per_interval": 0, "mine_amount_per_interval": 0, "rarity": 0, "mine_tier": 0 },
                { "name": "Composite",    "mine_interval": 0, "mine_energy_per_interval": 0, "mine_amount_per_interval": 0, "rarity": 0, "mine_tier": 0 },
                { "name": "Reactor Core", "mine_interval": 0, "mine_energy_per_interval": 0, "mine_amount_per_interval": 0, "rarity": 0, "mine_tier": 0 },
                { "name": "Rocket Part",  "mine_interval": 0, "mine_energy_per_interval": 0, "mine_amount_per_interval": 0, "rarity": 0, "mine_tier": 0 }
            ],
            "win_condition": [
                { "id": 10, "amount": 20 }
            ],
            "craft_recipes": [
                {
                    "name": "Steel",
                    "output_id": 6,
                    "output_amount": 1,
                    "inputs": [
                        { "id": 0, "amount": 3 },
                        { "id": 2, "amount": 1 },
                        { "id": 4, "amount": 1 }
                    ],
                    "craft_energy": 200,
                    "craft_time": 200000
                },
                {
                    "name": "Circuit",
                    "output_id": 7,
                    "output_amount": 1,
                    "inputs": [
                        { "id": 1, "amount": 2 },
                        { "id": 0, "amount": 1 },
                        { "id": 5, "amount": 1 }
                    ],
                    "craft_energy": 200,
                    "craft_time": 400000
                },
                {
                    "name": "Composite",
                    "output_id": 8,
                    "output_amount": 1,
                    "inputs": [
                        { "id": 6, "amount": 2 },
                        { "id": 1, "amount": 1 }
                    ],
                    "craft_energy": 300,
                    "craft_time": 200000
                },
                {
                    "name": "Reactor Core",
                    "output_id": 9,
                    "output_amount": 1,
                    "inputs": [
                        { "id": 2, "amount": 1 },
                        { "id": 3, "amount": 1 },
                        { "id": 5, "amount": 1 }
                    ],
                    "craft_energy": 500,
                    "craft_time": 1200000
                },
                {
                    "name": "Rocket Part",
                    "output_id": 10,
                    "output_amount": 1,
                    "inputs": [
                        { "id": 6, "amount": 2 },
                        { "id": 8, "amount": 1 },
                        { "id": 7, "amount": 1 },
                        { "id": 9, "amount": 1 }
                    ],
                    "craft_energy": 800,
                    "craft_time": 2000000
                }
            ],
            "action_buildbot_resource_cost": {
                "kMiningBot":      [{ "id": 1, "amount": 50 }],
                "kFactoryBot":     [{ "id": 1, "amount": 400 }, { "id": 2, "amount": 50 }],
                "kAdvancedMinerBot": [{ "id": 6, "amount": 10 }, { "id": 8, "amount": 10 }],
                "kHaulerBot":      [{ "id": 6, "amount": 10 }, { "id": 7, "amount": 5 }],
                "kScoutBot":       [{ "id": 6, "amount": 4 }],
                "kDisruptorBot":   [{ "id": 6, "amount": 4 }, { "id": 7, "amount": 2 }]
            },
            "variant_configs": [
                {
                    "variant": "kFactoryBot",
                    "cargo_capacity": -1,
                    "speed_multiplier": 1.0,
                    "can_mine": false,
                    "can_mine_tier2": false,
                    "scan_radius": 0,
                    "scan_max_distance": 0,
                    "buff_radius": 0,
                    "mine_speed_multiplier": 1.0,
                    "blast_radius": 0,
                    "aim_radius": 0,
                    "build_energy": 0,
                    "build_time": 0
                },
                {
                    "variant": "kMiningBot",
                    "cargo_capacity": 100,
                    "speed_multiplier": 1.0,
                    "can_mine": true,
                    "can_mine_tier2": false,
                    "scan_radius": 2,
                    "scan_max_distance": 7,
                    "buff_radius": 0,
                    "mine_speed_multiplier": 1.0,
                    "blast_radius": 0,
                    "aim_radius": 0,
                    "build_energy": 0,
                    "build_time": 0
                },
                {
                    "variant": "kAdvancedMinerBot",
                    "cargo_capacity": 100,
                    "speed_multiplier": 1.0,
                    "can_mine": true,
                    "can_mine_tier2": true,
                    "scan_radius": 2,
                    "scan_max_distance": 7,
                    "buff_radius": 0,
                    "mine_speed_multiplier": 1.0,
                    "blast_radius": 0,
                    "aim_radius": 0,
                    "build_energy": 1000,
                    "build_time": 1024000
                },
                {
                    "variant": "kHaulerBot",
                    "cargo_capacity": 2000,
                    "speed_multiplier": 1.0,
                    "can_mine": false,
                    "can_mine_tier2": false,
                    "scan_radius": 0,
                    "scan_max_distance": 0,
                    "buff_radius": 0,
                    "mine_speed_multiplier": 1.0,
                    "blast_radius": 0,
                    "aim_radius": 0,
                    "build_energy": 1500,
                    "build_time": 1500000
                },
                {
                    "variant": "kScoutBot",
                    "cargo_capacity": 0,
                    "speed_multiplier": 2.0,
                    "can_mine": false,
                    "can_mine_tier2": false,
                    "scan_radius": 4,
                    "scan_max_distance": 15,
                    "buff_radius": 2,
                    "mine_speed_multiplier": 2.0,
                    "blast_radius": 0,
                    "aim_radius": 0,
                    "build_energy": 500,
                    "build_time": 800000
                },
                {
                    "variant": "kDisruptorBot",
                    "cargo_capacity": 0,
                    "speed_multiplier": 2.0,
                    "can_mine": false,
                    "can_mine_tier2": false,
                    "scan_radius": 0,
                    "scan_max_distance": 0,
                    "buff_radius": 0,
                    "mine_speed_multiplier": 1.0,
                    "blast_radius": 3,
                    "aim_radius": 3,
                    "build_energy": 400,
                    "build_time": 1000000
                }
            ]
        }

## Players [/players]

### Get list of players for specifc game [GET]

+ Request (application/json)

        {
            "game_id": 1477870032,
            "player_ids": []
        }
        
## Join Game [/join_game]

### Join specifc game [PUT]

+ Request (application/json)

        {
                "game_id": 26614463,
                "player_name": "Team's Team",
                "player_key": 3067498284
        }

+ Response 200

        {
            "player_id":959957498
        }
            
## Scan Area [/scan]

### Scan target position [POST]

+ Request (application/json)

        {
                "game_id": 4542812,
                "player_id": 3387720906,
                "player_key": 4125750174,
                "bot_id": 972769850,
                "target_position": {
                    "x": 27,
                    "y": 31
                }
        }

## Players [/move]

### Move the specified bot to the specified target_position [POST]

+ Request (application/json)

        {
            "game_id": 4542812,
            "player_id": 3967043667,
            "player_key": 3067498284,
            "bot_id": 840476357,
            "target_position": {
                "x": 25,
                "y": 25
            }
        }


## Mine Target Position [/mine]

### Mine a position specified by target_position [POST]

+ Request (application/json)

        {
            "game_id": 4542812,
            "player_id": 3387720906,
            "player_key": 4125750174,
            "bot_id": 972769850,
            "target_position": {
                "x": 34,
                "y": 38
            },
            "target_chunk": {
                "id": 1,
                "amount": 84
            }
        }



## Players [/transfer]

### Transfer cargo from one bot to another [POST]

+ Request (application/json)

        {
            "game_id": 4542812,
            "player_id": 3967043667,
            "player_key": 3067498284,
            "bot_id": 3458995051,
            "target_position": {
                "x": 25,
                "y": 25
            },
            "target_id": 1312536966,
            "target_chunk": {
                "id": 1,
                "amount": 139
            }
        }

## Build Bot [/build_bot]

### Builds bot if required resources are available. Has to be factory bot. [POST]

+ Request (application/json)

        {
            "game_id": 4542812,
            "player_id": 3967043667,
            "player_key": 3067498284,
            "bot_id": 1312536966,
            "variant": "kMiningBot"
        }

## Craft [/craft]

### Craft an intermediate or finished good. Has to be factory bot. [POST]

+ Request (application/json)

        {
            "game_id": 4542812,
            "player_id": 3967043667,
            "player_key": 3067498284,
            "bot_id": 1312536966,
            "recipe_id": 0
        }

## Explode [/explode]

### Detonate a Disruptor bot, zeroing energy of all bots within blast radius. Destroys the Disruptor. [POST]

+ Request (application/json)

        {
            "game_id": 4542812,
            "player_id": 3967043667,
            "player_key": 3067498284,
            "bot_id": 1312536966
        }

## Players [/restart_game]

### Restart the current game [POST]

+ GameId (application/json)

        4542812

+ Response 200 (application/json)

        "kSuccess"
