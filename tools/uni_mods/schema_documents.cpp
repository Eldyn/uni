#include "uni_mods/schema_export.hpp"

// INFO: the canonical published schema documents. `uni_mods schema --out`
// writes them and the drift test keeps `contract/schemas/` byte-identical
// to this one source. Edit here, then regenerate the checked-in copies.
namespace uni_mods {

const std::vector<SchemaDocument>& SchemaDocuments() {
    static const std::vector<SchemaDocument> documents = {
        {"assets", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/assets.schema.json",
  "title": "Asset bundle index (assets/<bundle>/index.json)",
  "description": "Authoritative manifest for one asset bundle (D2); folder name is irrelevant. `slots` is open: `art` is a tiered image file, `emoji` a tiered glyph and `model` a tiered self-contained `.glb`/`.gltf` file. File paths are relative to the bundle folder and may not escape it.",
  "type": "object",
  "required": ["id", "slots"],
  "additionalProperties": true,
  "properties": {
    "id": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}$",
      "description": "Logical bundle id, unique within the mod."
    },
    "card": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}$",
      "description": "Optional binding to a cards/<id>.json entry, for cross-validation and orphan detection."
    },
    "license": {
      "type": "string"
    },
    "author": {
      "type": "string"
    },
    "slots": {
      "type": "object",
      "description": "Slot name to its variants. A slot may be a bare string (sugar for a single `high` variant) or an array of variants.",
      "additionalProperties": {
        "$ref": "#/$defs/slot"
      }
    },
    "uni:sounds": {
      "type": "object",
      "description": "Sound cue definitions of this bundle. Cue ids are bare and unique across all bundles of the mod; a dotted id is a core sound id.",
      "required": ["format_version", "cues"],
      "additionalProperties": false,
      "properties": {
        "format_version": {
          "type": "string",
          "pattern": "^1(\\.[0-9]+){0,2}$"
        },
        "cues": {
          "type": "object",
          "propertyNames": {
            "pattern": "^[a-z0-9_]{1,32}$"
          },
          "additionalProperties": {
            "$ref": "#/$defs/soundCue"
          }
        }
      }
    }
  },
  "$defs": {
    "tier": {
      "type": "string",
      "enum": ["high", "medium", "low"]
    },
    "soundTake": {
      "type": "object",
      "required": ["src"],
      "additionalProperties": false,
      "properties": {
        "src": {
          "type": "string",
          "minLength": 1,
          "description": "Path relative to the bundle folder; .m4a or .ogg."
        }
      }
    },
    "soundCue": {
      "type": "object",
      "required": ["takes"],
      "additionalProperties": false,
      "properties": {
        "takes": {
          "type": "array",
          "items": {
            "$ref": "#/$defs/soundTake"
          }
        },
        "gain": { "type": "number", "minimum": 0, "maximum": 1 },
        "pitch_range": {
          "type": "array",
          "items": { "type": "number", "minimum": 0.5, "maximum": 2 }
        },
        "channel": { "type": "string", "enum": ["ui", "board"] },
        "cooldown_ms": { "type": "integer", "minimum": 0, "maximum": 5000 },
        "max_concurrent": { "type": "integer", "minimum": 1, "maximum": 8 },
        "priority": { "type": "integer", "minimum": 0, "maximum": 10 }
      }
    },
    "slot": {
      "oneOf": [
        {
          "type": "string",
          "minLength": 1,
          "description": "Sugar: a single `high` variant."
        },
        {
          "type": "array",
          "items": {
            "$ref": "#/$defs/variant"
          }
        }
      ]
    },
    "variant": {
      "oneOf": [
        {
          "type": "object",
          "required": ["tier", "file"],
          "additionalProperties": true,
          "properties": {
            "tier": {
              "$ref": "#/$defs/tier"
            },
            "file": {
              "type": "string",
              "minLength": 1,
              "description": "Path relative to the bundle folder; may not escape it."
            }
          }
        },
        {
          "type": "object",
          "required": ["tier", "value"],
          "additionalProperties": true,
          "properties": {
            "tier": {
              "$ref": "#/$defs/tier"
            },
            "value": {
              "type": "string",
              "minLength": 1,
              "description": "Glyph for an emoji slot."
            }
          }
        }
      ]
    }
  }
}
)UNI_SCHEMA"},
        {"bindings", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/bindings.schema.json",
  "title": "Presentation binding (presentations/<name>.json), format version 1",
  "description": "One binding of a client event id to a presentation. The key names are listed in include/match/modload/binding_definition_keys.hpp; a test compares both. The file lives in presentations/ next to the old presentation kind; the top level key binding tells them apart. A case lists tests (the matcher, plus relation, which only a binding may use) and a present block. The client runs every case whose tests are all true. The matcher runs on the client, on the event as the server projected it for the viewer: a binding cannot read a field with the audience none (semantic check binding.field.audience) and gets a warning for a field with another audience than all (binding.field.audience.partial). A mod defines binding ids only in its own namespace (loader check binding.id.namespace) and may bind to its own events and to core events (binding.event.foreign).",
  "type": "object",
  "required": ["format_version", "binding"],
  "additionalProperties": false,
  "properties": {
    "format_version": {
      "type": "string",
      "pattern": "^1(\\.[0-9]+){0,2}$",
      "description": "Version of the file style. This build reads major version 1."
    },
    "binding": {
      "type": "object",
      "required": ["description", "event", "cases"],
      "additionalProperties": false,
      "properties": {
        "description": {
          "type": "object",
          "required": ["identifier"],
          "additionalProperties": false,
          "properties": {
            "identifier": {
              "type": "string",
              "pattern": "^[a-z0-9_]{1,32}:[a-z0-9_]{1,32}$",
              "description": "Full binding id, namespace:name. The namespace is the id of the defining mod."
            }
          }
        },
        "event": {
          "type": "string",
          "pattern": "^([a-z0-9_]{1,32}:)?[a-z0-9_]{1,32}$",
          "description": "The client event id: the wire type of a core event, or the full id of a mod event."
        },
        "cases": {
          "type": "array",
          "items": { "$ref": "#/$defs/case" }
        },
        "select": {
          "type": "string",
          "enum": ["all", "first"],
          "description": "all: every matching case applies. first: only the first matching case."
        }
      }
    }
  },
  "$defs": {
    "case": {
      "type": "object",
      "required": ["present"],
      "additionalProperties": false,
      "properties": {
        "tests": {
          "type": "array",
          "description": "All tests must be true for the case to apply. No tests: the case always applies.",
          "items": { "$ref": "#/$defs/test" }
        },
        "present": { "$ref": "#/$defs/present" }
      }
    },
    "test": {
      "type": "object",
      "required": ["test"],
      "additionalProperties": false,
      "properties": {
        "test": {
          "type": "string",
          "enum": ["equals", "in", "exists", "has_tag", "relation", "gt", "gte", "lt", "lte", "caused_by"]
        },
        "field": { "type": "string" },
        "streak": { "type": "string", "pattern": "^[A-Za-z0-9_.:-]{1,64}$" },
        "key": { "type": "string" },
        "key_field": { "type": "string" },
        "actor": { "type": "boolean" },
        "value": {},
        "values": { "type": "array" },
        "tag": { "type": "string" },
        "ancestor": { "type": "boolean" },
        "depth": { "type": "integer", "minimum": 1, "maximum": 8 },
        "role": { "type": "string", "enum": ["actor", "target"] },
        "relation": { "type": "string", "enum": ["self", "other"] },
        "negate": { "type": "boolean" }
      }
    },
    "present": {
      "type": "object",
      "additionalProperties": false,
      "properties": {
        "beats": {
          "type": "array",
          "description": "Animation beats. A beat is a list of animation IR steps.",
          "items": {
            "type": "array",
            "items": {
              "type": "object",
              "required": ["op", "target"],
              "additionalProperties": false,
              "properties": {
                "op": { "type": "string" },
                "target": { "type": "string" },
                "payload": { "type": "object" },
                "atS": { "type": "number", "minimum": 0 },
                "groupId": { "type": "string" }
              }
            }
          }
        },
        "sounds": {
          "type": "array",
          "items": {
            "type": "object",
            "required": ["sound"],
            "additionalProperties": false,
            "properties": {
              "sound": { "type": "string" },
              "volume": { "type": "number", "minimum": 0, "maximum": 1 },
              "pitch": { "type": "number", "minimum": 0.5, "maximum": 2 }
            }
          }
        },
        "log": {
          "type": "object",
          "required": ["variants"],
          "additionalProperties": false,
          "properties": {
            "variants": {
              "type": "array",
              "description": "Text keys. The client picks one with the FNV-1a hash over the event sequence.",
              "items": { "type": "string", "pattern": "^[A-Za-z0-9_.:-]{1,64}$" }
            },
            "params": {
              "type": "object",
              "propertyNames": { "pattern": "^[a-zA-Z0-9_]{1,32}$" },
              "additionalProperties": {
                "type": "object",
                "additionalProperties": false,
                "properties": {
                  "field": { "type": "string" },
                  "value": { "oneOf": [{ "type": "string" }, { "type": "number" }] },
                  "actor": { "type": "boolean" },
                  "streak": { "type": "string", "pattern": "^[A-Za-z0-9_.:-]{1,64}$" },
                  "key": { "type": "string" },
                  "key_field": { "type": "string" },
                  "card_part": { "enum": ["kind", "color"] },
                  "cause": { "type": "boolean" },
                  "default": { "oneOf": [{ "type": "string" }, { "type": "number" }] }
                }
              }
            }
          }
        },
        "glossary": {
          "type": "string",
          "pattern": "^([a-z0-9_]{1,32}:)?[a-z0-9_]{1,32}$",
          "description": "A keyword key for [k=...]."
        }
      }
    }
  }
}
)UNI_SCHEMA"},
        {"deck", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/deck.schema.json",
  "title": "Deck snapshot (decks/*.json)",
  "description": "A lobby-settings snapshot: mod list + card multiset + typed settings bag. Selecting a deck loads the whole snapshot at once.",
  "type": "object",
  "required": ["id", "name", "mods", "cards"],
  "additionalProperties": true,
  "properties": {
    "id": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}$"
    },
    "name": {
      "type": "string",
      "minLength": 1
    },
    "namespace": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}$",
      "description": "Owning mod id when the snapshot is shipped inside a mod folder."
    },
    "mods": {
      "type": "array",
      "items": {
        "type": "string",
        "pattern": "^[a-z0-9_]{1,32}$"
      }
    },
    "cards": {
      "type": "object",
      "description": "Kind id -> copy count multiset.",
      "additionalProperties": {
        "type": "integer",
        "minimum": 0
      },
      "propertyNames": {
        "pattern": "^[a-z0-9_]{1,32}:[a-z0-9_]{1,32}$"
      }
    },
    "settings": {
      "type": "object",
      "description": "Typed settings bag keyed `<declaring mod>:<setting>` — the same spelling a deck or rule writes in `@settings.<mod>:<setting>`. Values validate against mod-declared setting declarations.",
      "propertyNames": {
        "pattern": "^[a-z0-9_]{1,32}:[a-z0-9_]{1,32}$"
      }
    }
  }
}
)UNI_SCHEMA"},
        {"derived", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/derived.schema.json",
  "title": "Derived event definition (derived/<name>.json), format version 1",
  "description": "One derived event. The key names are listed in include/match/modload/derived_definition_keys.hpp; a test compares both. A derived event is a core client event that the engine emits right after a base client event. It carries a cause: the base event. A window definition opens a window for a seat (uni:open_on) and closes it (uni:close_on). A block definition (uni:window_of, uni:block_on) fires when an event concerns the seat of the open window; the engine reads the window as it was before the base event. Only the uni mod defines derived events (loader check derived.id.namespace). A matcher and a seat field may read a payload field with the audience all only (semantic check derived.field.audience).",
  "type": "object",
  "required": [
    "format_version",
    "derived_event"
  ],
  "additionalProperties": false,
  "properties": {
    "format_version": {
      "type": "string",
      "pattern": "^1(\\.[0-9]+){0,2}$",
      "description": "Version of the file style. This build reads major version 1."
    },
    "derived_event": {
      "type": "object",
      "required": [
        "uni:description",
        "uni:emits"
      ],
      "additionalProperties": false,
      "properties": {
        "uni:description": {
          "type": "object",
          "required": [
            "uni:identifier"
          ],
          "additionalProperties": false,
          "properties": {
            "uni:identifier": {
              "type": "string",
              "pattern": "^[a-z0-9_]{1,32}:[a-z0-9_]{1,32}$",
              "description": "Full derived event id, namespace:name."
            }
          }
        },
        "uni:emits": {
          "type": "string",
          "pattern": "^[a-z0-9_]{1,32}$",
          "description": "The core client event id that the engine emits."
        },
        "uni:open_on": {
          "type": "array",
          "description": "Window: a base event that matches one of these opens a window for the seat in its seat field, and the engine emits the event.",
          "items": {
            "$ref": "#/$defs/seat_matcher"
          }
        },
        "uni:close_on": {
          "type": "array",
          "description": "Window: a base event that matches one of these closes the window when its seat field names the seat of the window.",
          "items": {
            "$ref": "#/$defs/seat_matcher"
          }
        },
        "uni:block_on": {
          "type": "array",
          "description": "Block: a base event that matches one of these and names the seat of the open window makes the engine emit the event.",
          "items": {
            "$ref": "#/$defs/seat_matcher"
          }
        },
        "uni:window_of": {
          "type": "string",
          "pattern": "^[a-z0-9_]{1,32}:[a-z0-9_]{1,32}$",
          "description": "Block: the full id of the window definition."
        }
      }
    }
  },
  "$defs": {
    "matcher": {
      "type": "object",
      "required": [
        "uni:event"
      ],
      "additionalProperties": false,
      "properties": {
        "uni:event": {
          "type": "string",
          "pattern": "^([a-z0-9_]{1,32}:)?[a-z0-9_]{1,32}$",
          "description": "The client event id."
        },
        "uni:tests": {
          "type": "array",
          "description": "All tests must be true for the event to match.",
          "items": {
            "$ref": "#/$defs/test"
          }
        }
      }
    },
    "test": {
      "type": "object",
      "required": [
        "uni:test"
      ],
      "additionalProperties": false,
      "properties": {
        "uni:test": {
          "type": "string",
          "enum": [
            "equals",
            "in",
            "exists",
            "has_tag",
            "relation"
          ]
        },
        "uni:field": {
          "type": "string"
        },
        "uni:state": {
          "type": "string"
        },
        "uni:value": {},
        "uni:values": {
          "type": "array"
        },
        "uni:tag": {
          "type": "string"
        },
        "uni:relation": {
          "type": "string"
        },
        "uni:negate": {
          "type": "boolean"
        }
      }
    },
    "seat_matcher": {
      "type": "object",
      "required": [
        "uni:event",
        "uni:seat_field"
      ],
      "properties": {
        "uni:event": {
          "type": "string",
          "pattern": "^([a-z0-9_]{1,32}:)?[a-z0-9_]{1,32}$",
          "description": "The client event id."
        },
        "uni:tests": {
          "type": "array",
          "description": "All tests must be true for the event to match.",
          "items": {
            "$ref": "#/$defs/test"
          }
        },
        "uni:seat_field": {
          "type": "string",
          "pattern": "^[a-z0-9_]{1,32}$",
          "description": "The payload field of the matched event that names a seat. It must have the audience all."
        }
      },
      "additionalProperties": false
    }
  }
}
)UNI_SCHEMA"},
        {"entities", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/entities.schema.json",
  "title": "Entity definition (entities/<id>.json)",
  "description": "One namespaced entity type. Entities are declared as content: the server ingests and validates them fail-closed, and a mod never runs code. `components` maps a namespaced component name to its params; at most one component per exclusive family is allowed per entity (semantic check `entity.component.family`), and an unknown component name is an error (`entity.component.unknown`).",
  "type": "object",
  "required": ["id", "components"],
  "additionalProperties": true,
  "properties": {
    "id": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}$",
      "description": "Local entity id; full id is namespace:id."
    },
    "components": {
      "type": "object",
      "description": "Namespaced component names to params. Unknown names are rejected semantically; at most one component per exclusive family.",
      "properties": {
        "visual.model": { "$ref": "#/$defs/visual.model" },
        "visual.shader": { "$ref": "#/$defs/visual.shader" },
        "visual.sprite": { "$ref": "#/$defs/visual.sprite" },
        "visual.emoji": { "$ref": "#/$defs/visual.emoji" },
        "movement.arc": { "$ref": "#/$defs/movement.arc" },
        "movement.linear": { "$ref": "#/$defs/movement.linear" },
        "movement.ballistic": { "$ref": "#/$defs/movement.ballistic" },
        "movement.static": { "$ref": "#/$defs/movement.static" },
        "motion.oscillate": { "$ref": "#/$defs/motion.oscillate" },
        "motion.jitter": { "$ref": "#/$defs/motion.jitter" },
        "motion.spin": { "$ref": "#/$defs/motion.spin" },
        "motion.spring": { "$ref": "#/$defs/motion.spring" },
        "motion.follow": { "$ref": "#/$defs/motion.follow" },
        "emitter.particles": { "$ref": "#/$defs/emitter.particles" },
        "audio.sound": { "$ref": "#/$defs/audio.sound" },
        "outcome.resolver": { "$ref": "#/$defs/outcome.resolver" },
        "camera.shake": { "$ref": "#/$defs/camera.shake" },
        "camera.zoom": { "$ref": "#/$defs/camera.zoom" },
        "camera.punch": { "$ref": "#/$defs/camera.punch" },
        "screen.effect": { "$ref": "#/$defs/screen.effect" },
        "lifetime.ttl": { "$ref": "#/$defs/lifetime.ttl" },
        "lifetime.untilDespawn": { "$ref": "#/$defs/lifetime.untilDespawn" }
      },
      "additionalProperties": true
    }
  },
  "$defs": {
    "visual.model": {
      "type": "object",
      "required": ["model"],
      "additionalProperties": true,
      "description": "`url` and `hash` are server-owned: the server adds them when `model` resolves against the owning mod's asset bundle and drops any authored value, so a mod cannot point the client at an unverified address. `model`, `animation` and `size` stay authored.",
      "properties": {
        "model": {
          "type": "string",
          "description": "Asset slot token in the mod's `model` bundle; the server resolves it to a served .glb/.gltf URL plus content hash."
        },
        "animation": {
          "type": "string",
          "description": "Clip name to play at spawn. An `outcome.resolver` descriptor's `animation` overrides it."
        },
        "animation_loop": {
          "type": "string",
          "enum": ["repeat", "once"],
          "default": "repeat",
          "description": "`once` plays the clip and holds the last frame."
        },
        "animation_speed": { "type": "number", "minimum": 0, "maximum": 4, "default": 1 },
        "animation_fade": {
          "type": "number",
          "minimum": 0,
          "maximum": 1,
          "default": 0.15,
          "description": "Crossfade seconds when the clip changes."
        },
        "size": {
          "type": "number",
          "minimum": 0,
          "description": "Target largest bounding-box dimension in world units. Defaults to 1."
        },
        "url": {
          "type": "string",
          "readOnly": true,
          "description": "Server-added resolved asset URL. Authored values are dropped from the published defs."
        },
        "hash": {
          "type": "string",
          "readOnly": true,
          "description": "Server-added full content hash of the resolved file. Authored values are dropped from the published defs."
        }
      }
    },
    "visual.shader": {
      "type": "object",
      "required": ["shader"],
      "additionalProperties": true,
      "description": "`url` and `hash` are server-owned. The server adds them when `shader` resolves against the owning mod's `shader` asset bundle and drops authored values.",
      "properties": {
        "shader": { "type": "string" },
        "size": {
          "type": "number",
          "minimum": 0,
          "description": "Billboard size in world units. A non-positive value falls back to the client default."
        },
        "parameters": {
          "type": "array",
          "description": "Positional `uParams` rows: at most 8 rows of at most 4 numbers. The client clamps extra rows and columns.",
          "items": {
            "type": "array",
            "items": { "type": "number" }
          }
        },
        "url": {
          "type": "string",
          "readOnly": true,
          "description": "Server-added resolved shader URL. Authored values are dropped."
        },
        "hash": {
          "type": "string",
          "readOnly": true,
          "description": "Server-added full content hash of the resolved shader."
        },
        "face": {
          "type": "string",
          "description": "Optional token in the mod's `sprite` bundle. The shader samples it as `face`; absent means a 1x1 white face."
        },
        "face_url": {
          "type": "string",
          "readOnly": true,
          "description": "Server-added resolved face sprite URL. Authored values are dropped."
        },
        "face_hash": {
          "type": "string",
          "readOnly": true,
          "description": "Server-added full content hash of the resolved face sprite."
        }
      }
    },
    "visual.sprite": {
      "type": "object",
      "required": ["sprite"],
      "additionalProperties": true,
      "description": "`url` and `hash` are server-owned: the server adds them when `sprite` resolves against the owning mod's asset bundle and drops any authored value, so a mod cannot point the client at an unverified address. `sprite`, `size`, `animation` and `sheet` stay authored.",
      "properties": {
        "sprite": {
          "type": "string",
          "description": "Asset slot token in the mod's `sprite` bundle; the server resolves it to a served URL plus content hash."
        },
        "url": {
          "type": "string",
          "readOnly": true,
          "description": "Server-added resolved asset URL. Authored values are dropped from the published defs."
        },
        "hash": {
          "type": "string",
          "readOnly": true,
          "description": "Server-added full content hash of the resolved file. Authored values are dropped from the published defs."
        },
        "size": { "type": "number", "minimum": 0 },
        "animation": {
          "type": "string",
          "description": "Sheet clip name to play at spawn. Ignored without a valid `sheet`."
        },
        "sheet": {
          "type": "object",
          "additionalProperties": false,
          "required": ["columns", "rows"],
          "description": "Frame grid over one image. The client clamps every value; the server does not inspect the image.",
          "properties": {
            "columns": { "type": "integer", "minimum": 1, "maximum": 64 },
            "rows": { "type": "integer", "minimum": 1, "maximum": 64 },
            "count": {
              "type": "integer",
              "minimum": 1,
              "maximum": 256,
              "description": "Used frames in reading order. Default `columns * rows`."
            },
            "fps": { "type": "number", "minimum": 0, "maximum": 60, "default": 10 },
            "loop": { "type": "boolean", "default": true },
            "clips": {
              "type": "object",
              "description": "At most 16 named clips. Extra names are ignored.",
              "additionalProperties": { "$ref": "#/$defs/spriteClip" }
            }
          }
        }
      }
    },
    "spriteClip": {
      "type": "object",
      "additionalProperties": false,
      "description": "An inclusive column range inside one sheet row.",
      "properties": {
        "row": { "type": "integer", "minimum": 0, "default": 0 },
        "from": { "type": "integer", "minimum": 0, "default": 0 },
        "to": { "type": "integer", "minimum": 0 },
        "fps": { "type": "number", "minimum": 0, "maximum": 60 },
        "loop": { "type": "boolean" }
      }
    },
    "visual.emoji": {
      "type": "object",
      "required": ["glyph"],
      "additionalProperties": true,
      "properties": {
        "glyph": { "type": "string" },
        "size": { "type": "number", "minimum": 0 }
      }
    },
    "movement.arc": {
      "type": "object",
      "required": ["from", "to"],
      "additionalProperties": true,
      "properties": {
        "from": { "type": "string" },
        "to": { "type": "string" },
        "height": { "type": "number", "minimum": 0 }
      }
    },
    "movement.linear": {
      "type": "object",
      "required": ["from", "to"],
      "additionalProperties": true,
      "properties": {
        "from": { "type": "string" },
        "to": { "type": "string" }
      }
    },
    "movement.ballistic": {
      "type": "object",
      "required": ["from", "to"],
      "additionalProperties": true,
      "properties": {
        "from": { "type": "string" },
        "to": { "type": "string" },
        "speed": { "type": "number" },
        "gravity": { "type": "number" }
      }
    },
    "movement.static": {
      "type": "object",
      "additionalProperties": true
    },
    "motion.oscillate": {
      "type": "object",
      "required": ["axis", "amplitude", "hz"],
      "additionalProperties": true,
      "properties": {
        "axis": { "type": "string" },
        "amplitude": { "type": "number" },
        "hz": { "type": "number", "minimum": 0 }
      }
    },
    "motion.jitter": {
      "type": "object",
      "required": ["amplitude", "hz"],
      "additionalProperties": true,
      "properties": {
        "amplitude": { "type": "number" },
        "hz": { "type": "number", "minimum": 0 }
      }
    },
    "motion.spin": {
      "type": "object",
      "required": ["axis", "turns", "hz"],
      "additionalProperties": true,
      "properties": {
        "axis": { "type": "string" },
        "turns": { "type": "number" },
        "hz": { "type": "number", "minimum": 0 }
      }
    },
    "motion.spring": {
      "type": "object",
      "required": ["target", "stiffness", "damping"],
      "additionalProperties": true,
      "properties": {
        "target": { "type": "string" },
        "stiffness": { "type": "number", "minimum": 0 },
        "damping": { "type": "number", "minimum": 0 }
      }
    },
    "motion.follow": {
      "type": "object",
      "required": ["target", "strength"],
      "additionalProperties": true,
      "properties": {
        "target": { "type": "string" },
        "strength": { "type": "number", "minimum": 0 }
      }
    },
    "emitter.particles": {
      "type": "object",
      "description": "Particle burst vocabulary shared with the `emitParticles` animation step. Every field is optional; the client defaults and clamps the parsed values.",
      "additionalProperties": true,
      "properties": {
        "count": {
          "type": "integer",
          "minimum": 1,
          "maximum": 256,
          "default": 24,
          "description": "Particles per burst."
        },
        "lifetime": {
          "type": "number",
          "minimum": 0,
          "default": 0.6,
          "description": "Burst lifetime in seconds. Must be > 0; a non-positive value clamps to a small positive floor on the client."
        },
        "speed": {
          "type": "number",
          "minimum": 0,
          "default": 4,
          "description": "Initial speed in world units per second."
        },
        "spreadDeg": {
          "type": "number",
          "minimum": 0,
          "maximum": 360,
          "default": 90,
          "description": "Emission cone spread in degrees; 0 is straight ahead and 360 is a full sphere."
        },
        "gravity": {
          "type": "number",
          "default": -8,
          "description": "Vertical acceleration in world units per second squared."
        },
        "size": {
          "type": "number",
          "minimum": 0,
          "default": 0.08,
          "description": "Particle quad size in world units. Must be > 0; a non-positive value clamps to a small positive floor on the client."
        },
        "color": {
          "type": "string",
          "pattern": "^#[0-9a-fA-F]{6}$",
          "default": "#ffcc00",
          "description": "Particle tint as `#rrggbb`."
        },
        "colorEnd": {
          "type": "string",
          "pattern": "^#[0-9a-fA-F]{6}$",
          "description": "Tint at the end of life as `#rrggbb`. Defaults to `color`."
        },
        "additive": {
          "type": "boolean",
          "default": false,
          "description": "Adds light instead of covering what is behind."
        },
        "drag": {
          "type": "number",
          "minimum": 0,
          "maximum": 20,
          "default": 0,
          "description": "Velocity decay per second; 0 keeps the velocity."
        },
        "shape": {
          "type": "string",
          "enum": ["dot", "glow", "spark", "ring"],
          "default": "dot",
          "description": "Quad look: soft dot, glow halo, streak along the velocity, or an expanding ring."
        },
        "speedJitter": {
          "type": "number",
          "minimum": 0,
          "maximum": 1,
          "default": 0,
          "description": "Fraction of random speed loss per particle."
        },
        "sizeJitter": {
          "type": "number",
          "minimum": 0,
          "maximum": 1,
          "default": 0,
          "description": "Fraction of random size loss per particle."
        },
        "grow": {
          "type": "number",
          "minimum": 0,
          "maximum": 20,
          "default": 1,
          "description": "Size multiplier reached at the end of life; 1 keeps the size."
        }
      }
    },
    "audio.sound": {
      "type": "object",
      "required": ["clip"],
      "additionalProperties": true,
      "properties": {
        "clip": { "type": "string" },
        "spatial": { "type": "boolean" }
      }
    },
    "resolverDescriptor": {
      "type": "object",
      "additionalProperties": true,
      "properties": {
        "animation": { "type": "string" },
        "animation_loop": {
          "type": "string",
          "enum": ["repeat", "once"],
          "default": "repeat"
        },
        "animation_speed": { "type": "number", "minimum": 0, "maximum": 4, "default": 1 },
        "animation_fade": { "type": "number", "minimum": 0, "maximum": 1, "default": 0.15 },
        "sound": { "type": "string" },
        "motion": { "type": "string" },
        "model": { "type": "string" }
      }
    },
    "outcome.resolver": {
      "type": "object",
      "description": "Maps a namespaced outcome key (or `*` catch-all) to a descriptor; every emittable table key must resolve (semantic check `outcome.resolver.missing`).",
      "additionalProperties": { "$ref": "#/$defs/resolverDescriptor" }
    },
    "camera.shake": {
      "type": "object",
      "description": "Camera shake impulse: a short lateral displacement that decays back to zero. `intensity` is required; the client defaults and clamps the remaining fields.",
      "required": ["intensity"],
      "additionalProperties": true,
      "properties": {
        "intensity": {
          "type": "number",
          "minimum": 0,
          "maximum": 1,
          "default": 0.25,
          "description": "Peak lateral displacement in world units."
        },
        "duration": {
          "type": "number",
          "minimum": 0,
          "default": 0.35,
          "description": "Shake duration in seconds. Must be > 0; a non-positive value clamps to a small positive floor on the client."
        },
        "hz": {
          "type": "number",
          "minimum": 1,
          "maximum": 60,
          "default": 18,
          "description": "Shake oscillation frequency in hertz."
        }
      }
    },
    "camera.zoom": {
      "type": "object",
      "description": "Camera zoom impulse: a short dolly that eases in and back out. `factor` is required; the client defaults and clamps the remaining fields.",
      "required": ["factor"],
      "additionalProperties": true,
      "properties": {
        "factor": {
          "type": "number",
          "default": 1.15,
          "description": "Zoom multiplier: above 1 zooms in, below 1 zooms out. Clamped to 0.5..2 on the client."
        },
        "duration": {
          "type": "number",
          "minimum": 0,
          "default": 0.5,
          "description": "Zoom duration in seconds. Must be > 0; a non-positive value clamps to a small positive floor on the client."
        }
      }
    },
    "camera.punch": {
      "type": "object",
      "description": "Camera punch impulse: a short shove that attacks and settles. `axis` is required; the client defaults and clamps the remaining fields.",
      "required": ["axis"],
      "additionalProperties": true,
      "properties": {
        "axis": {
          "type": "string",
          "enum": ["view", "x", "y", "z"],
          "description": "Direction of the shove: `view` dollies toward the table along the camera axis, `x`/`y`/`z` push along that world axis."
        },
        "strength": {
          "type": "number",
          "default": 0.35,
          "description": "Push distance in world units. Clamped to 0..2 on the client."
        },
        "duration": {
          "type": "number",
          "minimum": 0,
          "default": 0.3,
          "description": "Punch duration in seconds. Must be > 0; a non-positive value clamps to a small positive floor on the client."
        }
      }
    },
    "screen.effect": {
      "type": "object",
      "required": ["effect"],
      "additionalProperties": true,
      "properties": {
        "effect": { "type": "string" },
        "intensity": { "type": "number" }
      }
    },
    "lifetime.ttl": {
      "type": "object",
      "required": ["seconds"],
      "additionalProperties": true,
      "properties": {
        "seconds": { "type": "number", "minimum": 0 }
      }
    },
    "lifetime.untilDespawn": {
      "type": "object",
      "additionalProperties": true
    }
  }
}
)UNI_SCHEMA"},
        {"events", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/events.schema.json",
  "title": "Event definition (events/<name>.json), format version 1",
  "description": "One event that a mod defines. The key names are listed in include/match/modload/event_definition_keys.hpp; a test compares both. A mod defines ids only in its own namespace, and only the uni mod defines uni: ids (loader check `event.id.namespace`). A payload field that sets no audience has the audience `none`.",
  "type": "object",
  "required": [
    "format_version",
    "event"
  ],
  "additionalProperties": false,
  "properties": {
    "format_version": {
      "type": "string",
      "pattern": "^1(\\.[0-9]+){0,2}$",
      "description": "Version of the file style. This build reads major version 1."
    },
    "event": {
      "type": "object",
      "required": [
        "uni:description"
      ],
      "additionalProperties": false,
      "properties": {
        "uni:description": {
          "type": "object",
          "required": [
            "uni:identifier"
          ],
          "additionalProperties": false,
          "properties": {
            "uni:identifier": {
              "type": "string",
              "pattern": "^[a-z0-9_]{1,32}:[a-z0-9_]{1,32}$",
              "description": "Full event id, namespace:name. The namespace is the id of the defining mod."
            }
          }
        },
        "uni:retention": {
          "type": "string",
          "enum": [
            "transient",
            "until_turn_end",
            "until_round_end",
            "log"
          ],
          "description": "How long the server keeps the event for a late joiner. The default is log."
        },
        "uni:payload": {
          "type": "object",
          "additionalProperties": false,
          "properties": {
            "uni:fields": {
              "type": "object",
              "description": "Payload field name to its declaration.",
              "additionalProperties": {
                "type": "object",
                "required": [
                  "uni:type"
                ],
                "additionalProperties": false,
                "properties": {
                  "uni:type": {
                    "type": "string",
                    "enum": [
                      "seat",
                      "color",
                      "integer",
                      "number",
                      "boolean",
                      "string"
                    ]
                  },
                  "uni:audience": {
                    "type": "string",
                    "enum": [
                      "all",
                      "actor",
                      "target",
                      "owner",
                      "none"
                    ],
                    "description": "Who may receive the field. The default is none."
                  }
                }
              }
            }
          }
        },
        "uni:context": {
          "type": "array",
          "description": "Streak values that the event requests. Streaks are a later ticket; the names are not resolved yet.",
          "items": {
            "type": "string"
          }
        }
      }
    }
  }
}
)UNI_SCHEMA"},
        {"glossary", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/glossary.schema.json",
  "title": "Glossary entry (glossary/<name>.json), format version 1",
  "description": "One explicit glossary entry. It holds translation keys only; the texts come from the texts files of the same mod. The key names are listed in include/match/modload/glossary_entries.hpp; a test compares both. An explicit entry replaces the automatic entry of a card with the same id, inside the same mod only. A mod defines ids only in its own namespace, and only the uni mod defines uni: ids (loader check glossary.id.namespace). The key syntax and the key namespace are semantic checks (glossary.key.syntax, glossary.key.namespace).",
  "type": "object",
  "required": [
    "format_version",
    "glossary_entry"
  ],
  "additionalProperties": false,
  "properties": {
    "format_version": {
      "type": "string",
      "pattern": "^1(\\.[0-9]+){0,2}$",
      "description": "Version of the file style. This build reads major version 1."
    },
    "glossary_entry": {
      "type": "object",
      "required": [
        "uni:description",
        "uni:label_key",
        "uni:description_key"
      ],
      "additionalProperties": false,
      "properties": {
        "uni:description": {
          "type": "object",
          "required": [
            "uni:identifier"
          ],
          "additionalProperties": false,
          "properties": {
            "uni:identifier": {
              "type": "string",
              "pattern": "^[a-z0-9_]{1,32}:[a-z0-9_]{1,32}$",
              "description": "Full entry id, namespace:name. The namespace is the id of the defining mod."
            }
          }
        },
        "uni:label_key": {
          "type": "string",
          "description": "Translation key of the label. A key, never a text."
        },
        "uni:description_key": {
          "type": "string",
          "description": "Translation key of the description. A key, never a text."
        }
      }
    }
  }
}
)UNI_SCHEMA"},
        {"mod", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/mod.schema.json",
  "title": "Mod manifest (mod.json)",
  "description": "One mod folder's manifest body. The file is the v1 envelope `{format_version, mod}`; this schema validates the `mod` body. The folder name is a suggested id, the manifest identifier is authoritative. Metadata only; content lives in entry-set directories (kinds/, rules/, statuses/, mutations/, decks/, attributes/, assets/, tables/, entities/, presentations/) auto-detected by the loader.",
  "type": "object",
  "required": ["identifier", "name", "version"],
  "additionalProperties": true,
  "properties": {
    "identifier": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}$",
      "description": "v1 manifest id. Globally unique namespace across the mods folder."
    },
    "id": false,
    "api": false,
    "dev_only": false,
    "name": {
      "type": "string",
      "minLength": 1
    },
    "version": {
      "type": "string",
      "minLength": 1,
      "description": "Semver of the content, not the schema."
    },
    "requires": {
      "type": "array",
      "items": {
        "type": "object",
        "required": ["mod"],
        "additionalProperties": true,
        "properties": {
          "mod": { "type": "string" },
          "version": { "type": "string" }
        }
      }
    },
    "tags": {
      "type": "object",
      "additionalProperties": true,
      "properties": {
        "uses": {
          "type": "array",
          "items": { "type": "string" }
        }
      }
    },
    "modifies": {
      "type": "array",
      "items": {
        "type": "object",
        "required": ["kind", "selector"],
        "additionalProperties": true,
        "properties": {
          "kind": { "type": "string" },
          "selector": { "type": "string" },
          "reason": { "type": "string" }
        }
      }
    },
    "development_only": {
      "type": "boolean",
      "description": "v1 spelling of dev_only: the loader omits it from production builds."
    },
    "description": {
      "type": "string"
    },
    "author": {
      "type": "string"
    },
    "settings": {
      "type": "array",
      "description": "Named settings this mod declares, validated against deck settings values.",
      "items": {
        "type": "object",
        "required": ["id", "type", "default"],
        "additionalProperties": true,
        "properties": {
          "id": {
            "type": "string",
            "pattern": "^[a-z0-9_]{1,32}$"
          },
          "type": {
            "type": "string",
            "enum": ["int"],
            "description": "v1 settings are integers; every other type is ignored by the loader, so it is rejected here."
          },
          "default": {
            "type": "integer"
          },
          "range": {},
          "description": {
            "type": "string"
          },
          "label": {
            "type": "string",
            "description": "Text key of the lobby label, looked up in the mod's texts."
          },
          "unit": {
            "type": "string",
            "description": "Text key of the value format; `{count}` is the value."
          },
          "step": {
            "type": "integer",
            "minimum": 1,
            "description": "Lobby slider step; default 1."
          },
          "visibility": {
            "type": "string",
            "enum": ["lobby", "hidden"],
            "description": "`lobby` shows the setting in the lobby form; `hidden` keeps it to the deck. Default `hidden`."
          }
        }
      }
    },
    "prompts": {
      "type": "array",
      "description": "Prompt kinds this mod declares (prompt envelope vocabulary)."
    },
    "signals": {
      "type": "array",
      "description": "Named signals this mod may emit via emit_signal."
    }
  }
}
)UNI_SCHEMA"},
        {"mutations", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/mutations.schema.json",
  "title": "Mutation definitions (mutations.json)",
  "description": "A JSON array of mutations. The validator detects conflicts; this schema only constrains shape.",
  "type": "array",
  "items": {
    "$ref": "#/$defs/mutation"
  },
  "$defs": {
    "localId": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}$"
    },
    "namespacedId": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}:[a-z0-9_]{1,32}$"
    },
    "stepId": {
      "type": "string",
      "pattern": "^(?!s[0-9]*$)[a-z0-9_]{1,32}$",
      "description": "Mutation step selector; a bare `s` and s<N>, #when, #let and #arg.* are reserved."
    },
    "stepList": {
      "type": "array",
      "items": {
        "type": "object"
      }
    },
    "listStepMatch": {
      "type": "object",
      "additionalProperties": true,
      "properties": {
        "id": {
          "$ref": "#/$defs/stepId"
        },
        "verb": {
          "type": "string"
        },
        "with": {
          "$ref": "#/$defs/stepList"
        },
        "steps": {
          "$ref": "#/$defs/stepList"
        }
      },
      "oneOf": [
        {
          "required": [
            "id",
            "with"
          ]
        },
        {
          "required": [
            "id",
            "steps"
          ]
        },
        {
          "required": [
            "verb",
            "with"
          ]
        },
        {
          "required": [
            "verb",
            "steps"
          ]
        }
      ]
    },
    "selectorStepMatch": {
      "type": "object",
      "additionalProperties": true,
      "properties": {
        "id": {
          "$ref": "#/$defs/stepId"
        },
        "verb": {
          "type": "string"
        },
        "with": false,
        "steps": false,
        "before": false,
        "after": false
      },
      "oneOf": [
        {
          "required": [
            "id"
          ]
        },
        {
          "required": [
            "verb"
          ]
        }
      ]
    },
    "wrapStepMatch": {
      "type": "object",
      "additionalProperties": true,
      "properties": {
        "id": {
          "$ref": "#/$defs/stepId"
        },
        "verb": {
          "type": "string"
        },
        "before": {
          "$ref": "#/$defs/stepList"
        },
        "after": {
          "$ref": "#/$defs/stepList"
        },
        "with": false,
        "steps": false
      },
      "oneOf": [
        {
          "required": [
            "id"
          ]
        },
        {
          "required": [
            "verb"
          ]
        }
      ]
    },
    "kindRef": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}:[a-z0-9_]{1,32}$"
    },
    "mutation": {
      "type": "object",
      "additionalProperties": true,
      "oneOf": [
        {
          "type": "object",
          "required": [
            "identifier",
            "target",
            "replace_step"
          ]
        },
        {
          "type": "object",
          "required": [
            "identifier",
            "target",
            "insert_before"
          ]
        },
        {
          "type": "object",
          "required": [
            "identifier",
            "target",
            "insert_after"
          ]
        },
        {
          "type": "object",
          "required": [
            "identifier",
            "target",
            "remove_step"
          ]
        },
        {
          "type": "object",
          "required": [
            "identifier",
            "target",
            "wrap"
          ]
        }
      ],
      "properties": {
        "identifier": {
          "$ref": "#/$defs/namespacedId"
        },
        "id": false,
        "mode": false,
        "position": false,
        "where": false,
        "replacement": false,
        "target": {
          "type": "string"
        },
        "replace_step": {
          "$ref": "#/$defs/listStepMatch"
        },
        "insert_before": {
          "$ref": "#/$defs/listStepMatch"
        },
        "insert_after": {
          "$ref": "#/$defs/listStepMatch"
        },
        "remove_step": {
          "$ref": "#/$defs/selectorStepMatch"
        },
        "wrap": {
          "$ref": "#/$defs/wrapStepMatch"
        }
      }
    }
  }
}
)UNI_SCHEMA"},
        {"presentations", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/presentations.schema.json",
  "title": "Presentation definition (presentations/<id>.json)",
  "description": "One targetable presentation / affliction. Presentations are mod content: the server ingests and validates them fail-closed. Per-modifier merge mode is engine-owned per kind, so content carries no `mode` field; a stray `mode` is rejected semantically (`presentation.mode.forbidden`). Unknown modifier kinds are errors (`presentation.kind.unknown`); `target` grammar and trigger sources are validated semantically.",
  "type": "object",
  "required": ["id", "target", "modifiers"],
  "additionalProperties": true,
  "properties": {
    "id": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}$",
      "description": "Local presentation id; full id is namespace:id."
    },
    "target": {
      "type": "string",
      "description": "Where the presentation applies: a named anchor or a card/seat/entity address. Grammar validated semantically (`presentation.target`)."
    },
    "priority": {
      "type": "integer",
      "description": "Merge priority within a kind; higher wins."
    },
    "modifiers": {
      "type": "array",
      "description": "Ordered modifier list; merge behaviour is engine-owned per kind. Non-empty is enforced semantically.",
      "items": {
        "type": "object",
        "required": ["kind"],
        "additionalProperties": true,
        "properties": {
          "kind": {
            "type": "string",
            "description": "Modifier kind. The engine owns the kind -> merge-mode table, so the vocabulary is validated semantically (`presentation.kind.unknown`)."
          },
          "duration": { "type": "number", "minimum": 0 }
        }
      }
    },
    "triggers": {
      "type": "array",
      "description": "Client-evaluated install conditions; `on` absent means always-on.",
      "items": {
        "type": "object",
        "additionalProperties": true,
        "properties": {
          "on": { "type": "string" },
          "where": { "type": "object" },
          "duration": { "type": "number", "minimum": 0 }
        }
      }
    }
  }
}
)UNI_SCHEMA"},
        {"rules", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/rules.schema.json",
  "title": "Rule definitions (rules.json)",
  "description": "Rules are pure event + step lists with no card. A rule is canonical (`identifier` + `event` + `steps`, with an optional `when` guard). A `when` is an expression string or exactly one all_of/any_of/none_of group. Status definitions share the file under the `statuses` key. The loader accepts the object form {\"rules\": [...], \"statuses\": [...]} and a bare rule-entry object.",
  "oneOf": [
    {
      "type": "array",
      "items": {
        "$ref": "#/$defs/rule"
      }
    },
    {
      "type": "object",
      "additionalProperties": true,
      "properties": {
        "rules": {
          "type": "array",
          "items": {
            "$ref": "#/$defs/rule"
          }
        },
        "statuses": {
          "type": "array",
          "items": {
            "$ref": "#/$defs/status"
          }
        }
      }
    }
  ],
  "$defs": {
    "localId": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}$"
    },
    "namespacedId": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}:[a-z0-9_]{1,32}$"
    },
    "publicStepId": {
      "type": "string",
      "pattern": "^(?!s[0-9]*$)[a-z0-9_]{1,32}$",
      "description": "Public mutation point; a bare `s` and s<N>, #when, #let and #arg.* are reserved."
    },
    "step": {
      "type": "object",
      "properties": {
        "id": {
          "$ref": "#/$defs/publicStepId"
        },
        "when": {
          "$ref": "#/$defs/condition"
        }
      },
      "additionalProperties": true
    },
    "condition": {
      "oneOf": [
        {
          "type": "string"
        },
        {
          "type": "object",
          "required": [
            "all_of"
          ],
          "additionalProperties": false,
          "properties": {
            "all_of": {
              "type": "array",
              "items": {
                "$ref": "#/$defs/condition"
              }
            }
          }
        },
        {
          "type": "object",
          "required": [
            "any_of"
          ],
          "additionalProperties": false,
          "properties": {
            "any_of": {
              "type": "array",
              "items": {
                "$ref": "#/$defs/condition"
              }
            }
          }
        },
        {
          "type": "object",
          "required": [
            "none_of"
          ],
          "additionalProperties": false,
          "properties": {
            "none_of": {
              "type": "array",
              "items": {
                "$ref": "#/$defs/condition"
              }
            }
          }
        }
      ]
    },
    "rule": {
      "type": "object",
      "additionalProperties": true,
      "required": [
        "identifier",
        "event",
        "steps"
      ],
      "properties": {
        "id": false,
        "hooks": false,
        "where": false,
        "nodes": false,
        "graph": false,
        "identifier": {
          "$ref": "#/$defs/namespacedId"
        },
        "title": {
          "type": "string"
        },
        "description": {
          "type": "string"
        },
        "tags": {
          "type": "array",
          "items": {
            "$ref": "#/$defs/namespacedId"
          }
        },
        "event": {
          "type": "string",
          "pattern": "^(before|after):[a-z0-9_]+$"
        },
        "when": {
          "$ref": "#/$defs/condition"
        },
        "steps": {
          "type": "array",
          "items": {
            "$ref": "#/$defs/step"
          }
        }
      }
    },
    "status": {
      "type": "object",
      "additionalProperties": true,
      "required": [
        "identifier",
        "stack"
      ],
      "properties": {
        "id": false,
        "stack_policy": false,
        "hidden": false,
        "identifier": {
          "$ref": "#/$defs/namespacedId"
        },
        "title": {
          "type": "string"
        },
        "stack": {
          "type": "string",
          "pattern": "^(replace|accumulate|refresh|ignore)$"
        },
        "scope": {
          "type": "string",
          "enum": [
            "seat"
          ],
          "description": "Only seat-scoped statuses have an engine representation."
        },
        "duration": {
          "type": "string",
          "enum": [
            "until_removed"
          ]
        },
        "display": {
          "type": "object",
          "additionalProperties": true
        },
        "visibility": {
          "type": "string",
          "enum": [
            "public",
            "owner",
            "strict_owner",
            "hidden"
          ]
        }
      }
    }
  }
}
)UNI_SCHEMA"},
        {"streaks", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/streaks.schema.json",
  "title": "Streak definition (streaks/<name>.json), format version 1",
  "description": "One streak that a mod defines. The key names are listed in include/match/modload/streak_definition_keys.hpp; a test compares both. A streak is a counter that the engine updates from client events. The value of a streak is public to every seat, so a matcher, uni:group_by, and uni:value_field may read a payload field with the audience all only (semantic check streak.field.audience). A mod defines ids only in its own namespace, and only the uni mod defines uni: ids (loader check streak.id.namespace).",
  "type": "object",
  "required": [
    "format_version",
    "streak"
  ],
  "additionalProperties": false,
  "properties": {
    "format_version": {
      "type": "string",
      "pattern": "^1(\\.[0-9]+){0,2}$",
      "description": "Version of the file style. This build reads major version 1."
    },
    "streak": {
      "type": "object",
      "required": [
        "uni:description",
        "uni:type",
        "uni:matcher"
      ],
      "additionalProperties": false,
      "properties": {
        "uni:description": {
          "type": "object",
          "required": [
            "uni:identifier"
          ],
          "additionalProperties": false,
          "properties": {
            "uni:identifier": {
              "type": "string",
              "pattern": "^[a-z0-9_]{1,32}:[a-z0-9_]{1,32}$",
              "description": "Full streak id, namespace:name. The namespace is the id of the defining mod."
            }
          }
        },
        "uni:type": {
          "type": "string",
          "enum": [
            "run",
            "total",
            "last_value"
          ],
          "description": "run counts consecutive matches, total counts all matches, last_value stores a payload field of the last match and of the one before it."
        },
        "uni:matcher": {
          "$ref": "#/$defs/matcher"
        },
        "uni:group_by": {
          "type": "string",
          "pattern": "^[a-z0-9_]{1,32}$",
          "description": "A payload field of the matched event with the audience all. The streak keeps one count for each value."
        },
        "uni:value_field": {
          "type": "string",
          "pattern": "^[a-z0-9_]{1,32}$",
          "description": "last_value only: the payload field to store."
        },
        "uni:reset_on": {
          "type": "array",
          "description": "A run only: an event that matches one of these matchers sets the count to 0.",
          "items": {
            "$ref": "#/$defs/matcher"
          }
        }
      }
    }
  },
  "$defs": {
    "matcher": {
      "type": "object",
      "required": [
        "uni:event"
      ],
      "additionalProperties": false,
      "properties": {
        "uni:event": {
          "type": "string",
          "pattern": "^([a-z0-9_]{1,32}:)?[a-z0-9_]{1,32}$",
          "description": "The client event id."
        },
        "uni:tests": {
          "type": "array",
          "description": "All tests must be true for the event to match.",
          "items": {
            "$ref": "#/$defs/test"
          }
        }
      }
    },
    "test": {
      "type": "object",
      "required": [
        "uni:test"
      ],
      "additionalProperties": false,
      "properties": {
        "uni:test": {
          "type": "string",
          "enum": [
            "equals",
            "in",
            "exists",
            "has_tag",
            "relation"
          ]
        },
        "uni:field": {
          "type": "string"
        },
        "uni:state": {
          "type": "string"
        },
        "uni:value": {},
        "uni:values": {
          "type": "array"
        },
        "uni:tag": {
          "type": "string"
        },
        "uni:relation": {
          "type": "string"
        },
        "uni:negate": {
          "type": "boolean"
        }
      }
    }
  }
}
)UNI_SCHEMA"},
        {"tables", R"UNI_SCHEMA({
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://playuni.app/contract/schemas/tables.schema.json",
  "title": "Outcome table (tables/<id>.json)",
  "description": "One weighted outcome table. A table is mod content: the server ingests, validates and rolls it; a mod never computes an outcome. Entry keys are auto-namespaced namespace:key on the wire. `value` and `roll` are mutually exclusive; a nested `roll` reuses the roll spec {sides,count,keep?} and its total becomes the outcome value. `where` is a 10.2 condition evaluated against the live store.",
  "type": "object",
  "required": ["id", "entries"],
  "additionalProperties": true,
  "properties": {
    "id": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}$",
      "description": "Local table id; full id is namespace:id."
    },
    "title": {
      "type": "string"
    },
    "description": {
      "type": "string"
    },
    "entries": {
      "type": "array",
      "description": "Weighted outcome entries. Non-empty is enforced semantically.",
      "items": {
        "$ref": "#/$defs/entry"
      }
    }
  },
  "$defs": {
    "localToken": {
      "type": "string",
      "pattern": "^[a-z0-9_]{1,32}$"
    },
    "rollSpec": {
      "type": "object",
      "required": ["sides", "count"],
      "additionalProperties": true,
      "properties": {
        "sides": {
          "type": "integer",
          "minimum": 1,
          "maximum": 1000000
        },
        "count": {
          "type": "integer",
          "minimum": 1,
          "maximum": 1000
        },
        "keep": {
          "type": "integer",
          "minimum": 1,
          "maximum": 1000
        }
      }
    },
    "entry": {
      "type": "object",
      "required": ["key", "weight"],
      "additionalProperties": true,
      "properties": {
        "key": {
          "$ref": "#/$defs/localToken",
          "description": "Local outcome key; auto-namespaced namespace:key."
        },
        "weight": {
          "type": "integer",
          "minimum": 1,
          "maximum": 1000000
        },
        "value": {
          "type": "integer",
          "description": "Outcome value when no nested roll is present."
        },
        "roll": {
          "$ref": "#/$defs/rollSpec",
          "description": "Optional nested roll; its total becomes the value."
        },
        "where": {
          "type": "object",
          "description": "Optional 10.2 condition; ineligible entries are excluded."
        }
      }
    }
  }
}
)UNI_SCHEMA"},
    };
    return documents;
}

}  // namespace uni_mods
