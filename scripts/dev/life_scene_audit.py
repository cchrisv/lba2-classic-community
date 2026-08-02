#!/usr/bin/env python3
"""Fail-closed, scanner-reported audit of LBA2 SCENE.HQR Life programs.

This tool imports the repository's canonical HQR decoder and follows the
LoadScene layout in SOURCES/DISKFUNC.CPP. It never writes decompressed retail
bytes: its report contains only structural counts and decoded metadata.

The Life decoder is deliberately not a byte-pattern search. It consumes LM
instructions, the nested LF expression and its typed test, and signed S16
Life-relative branch targets. A script with an unknown or truncated construct
is reported as a coverage gap; no rows after that point are inferred.
"""
from __future__ import print_function

import argparse
import importlib.util
import os
import struct
import sys


SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
HQR_INSPECT = os.path.join(SCRIPT_DIR, "hqr_inspect.py")
EXPECTED = {
    "slots": 224,
    "present": 223,
    "scenes": 222,
    "nonhero_actors": 2893,
    "life_scripts": 3115,
    "life_bytes": 336139,
}

SAVED_STATE_EXTERNAL_ENTRY_BOUNDARY = {
    "scope": "scanner-reported fresh-start/direct-entry structural boundary",
    "enumerable": False,
    "reason": "SAVEGAME.CPP restores persisted OffsetLife and the raw ExeSwitch record; arbitrary imported save values are external runtime entries",
}

# SOURCES/COMMON.H. Values are kept here as the data-format contract, with
# operand forms derived from SOURCES/GERELIFE.CPP's DoLife/DoFuncLife.
LM_COMPORTEMENT_HERO = 30
LM_ECLAIR = 65
LM_PLUIE = 96
LF_COMPORTEMENT_HERO = 20
LF_CONE_VIEW = 12
C_DISCRET = 3
ANIM_3DS = 1 << 18

LM_NAMES = {
    0: "LM_END", 1: "LM_NOP", 2: "LM_SNIF", 3: "LM_OFFSET", 4: "LM_NEVERIF",
    10: "LM_PALETTE", 11: "LM_RETURN", 12: "LM_IF", 13: "LM_SWIF",
    14: "LM_ONEIF", 15: "LM_ELSE", 16: "LM_ENDIF", 17: "LM_BODY",
    18: "LM_BODY_OBJ", 19: "LM_ANIM", 20: "LM_ANIM_OBJ", 21: "LM_SET_CAMERA",
    22: "LM_CAMERA_CENTER", 23: "LM_SET_TRACK", 24: "LM_SET_TRACK_OBJ",
    25: "LM_MESSAGE", 26: "LM_FALLABLE", 27: "LM_SET_DIR", 28: "LM_SET_DIR_OBJ",
    29: "LM_CAM_FOLLOW", 30: "LM_COMPORTEMENT_HERO", 31: "LM_SET_VAR_CUBE",
    32: "LM_COMPORTEMENT", 33: "LM_SET_COMPORTEMENT",
    34: "LM_SET_COMPORTEMENT_OBJ", 35: "LM_END_COMPORTEMENT",
    36: "LM_SET_VAR_GAME", 37: "LM_KILL_OBJ", 38: "LM_SUICIDE",
    39: "LM_USE_ONE_LITTLE_KEY", 40: "LM_GIVE_GOLD_PIECES", 41: "LM_END_LIFE",
    42: "LM_STOP_L_TRACK", 43: "LM_RESTORE_L_TRACK", 44: "LM_MESSAGE_OBJ",
    45: "LM_INC_CHAPTER", 46: "LM_FOUND_OBJECT", 47: "LM_SET_DOOR_LEFT",
    48: "LM_SET_DOOR_RIGHT", 49: "LM_SET_DOOR_UP", 50: "LM_SET_DOOR_DOWN",
    51: "LM_GIVE_BONUS", 52: "LM_CHANGE_CUBE", 53: "LM_OBJ_COL",
    54: "LM_BRICK_COL", 55: "LM_OR_IF", 56: "LM_INVISIBLE",
    57: "LM_SHADOW_OBJ", 58: "LM_POS_POINT", 59: "LM_SET_MAGIC_LEVEL",
    60: "LM_SUB_MAGIC_POINT", 61: "LM_SET_LIFE_POINT_OBJ",
    62: "LM_SUB_LIFE_POINT_OBJ", 63: "LM_HIT_OBJ", 64: "LM_PLAY_ACF",
    65: "LM_ECLAIR", 66: "LM_INC_CLOVER_BOX", 67: "LM_SET_USED_INVENTORY",
    68: "LM_ADD_CHOICE", 69: "LM_ASK_CHOICE", 70: "LM_INIT_BUGGY",
    71: "LM_MEMO_ARDOISE", 72: "LM_SET_HOLO_POS", 73: "LM_CLR_HOLO_POS",
    74: "LM_ADD_FUEL", 75: "LM_SUB_FUEL", 76: "LM_SET_GRM",
    77: "LM_SET_CHANGE_CUBE", 78: "LM_MESSAGE_ZOE", 79: "LM_FULL_POINT",
    80: "LM_BETA", 81: "LM_FADE_TO_PAL", 82: "LM_ACTION", 83: "LM_SET_FRAME",
    84: "LM_SET_SPRITE", 85: "LM_SET_FRAME_3DS", 86: "LM_IMPACT_OBJ",
    87: "LM_IMPACT_POINT", 88: "LM_ADD_MESSAGE", 89: "LM_BULLE",
    90: "LM_NO_CHOC", 91: "LM_ASK_CHOICE_OBJ", 92: "LM_CINEMA_MODE",
    93: "LM_SAVE_HERO", 94: "LM_RESTORE_HERO", 95: "LM_ANIM_SET", 96: "LM_PLUIE",
    97: "LM_GAME_OVER", 98: "LM_THE_END", 99: "LM_ESCALATOR",
    100: "LM_PLAY_MUSIC", 101: "LM_TRACK_TO_VAR_GAME",
    102: "LM_VAR_GAME_TO_TRACK", 103: "LM_ANIM_TEXTURE",
    104: "LM_ADD_MESSAGE_OBJ", 105: "LM_BRUTAL_EXIT", 106: "LM_REM",
    107: "LM_ECHELLE", 108: "LM_SET_ARMURE", 109: "LM_SET_ARMURE_OBJ",
    110: "LM_ADD_LIFE_POINT_OBJ", 111: "LM_STATE_INVENTORY", 112: "LM_AND_IF",
    113: "LM_SWITCH", 114: "LM_OR_CASE", 115: "LM_CASE", 116: "LM_DEFAULT",
    117: "LM_BREAK", 118: "LM_END_SWITCH", 119: "LM_SET_HIT_ZONE",
    120: "LM_SAVE_COMPORTEMENT", 121: "LM_RESTORE_COMPORTEMENT",
    122: "LM_SAMPLE", 123: "LM_SAMPLE_RND", 124: "LM_SAMPLE_ALWAYS",
    125: "LM_SAMPLE_STOP", 126: "LM_REPEAT_SAMPLE", 127: "LM_BACKGROUND",
    128: "LM_ADD_VAR_GAME", 129: "LM_SUB_VAR_GAME", 130: "LM_ADD_VAR_CUBE",
    131: "LM_SUB_VAR_CUBE", 133: "LM_SET_RAIL", 134: "LM_INVERSE_BETA",
    135: "LM_NO_BODY", 136: "LM_ADD_GOLD_PIECES", 137: "LM_STOP_L_TRACK_OBJ",
    138: "LM_RESTORE_L_TRACK_OBJ", 139: "LM_SAVE_COMPORTEMENT_OBJ",
    140: "LM_RESTORE_COMPORTEMENT_OBJ", 141: "LM_SPY", 142: "LM_DEBUG",
    143: "LM_DEBUG_OBJ", 144: "LM_POPCORN", 145: "LM_FLOW_POINT",
    146: "LM_FLOW_OBJ", 147: "LM_SET_ANIM_DIAL", 148: "LM_PCX",
    149: "LM_END_MESSAGE", 150: "LM_END_MESSAGE_OBJ", 151: "LM_PARM_SAMPLE",
    152: "LM_NEW_SAMPLE", 153: "LM_POS_OBJ_AROUND", 154: "LM_PCX_MESS_OBJ",
}

LF_NAMES = {
    0: "LF_COL", 1: "LF_COL_OBJ", 2: "LF_DISTANCE", 3: "LF_ZONE",
    4: "LF_ZONE_OBJ", 5: "LF_BODY", 6: "LF_BODY_OBJ", 7: "LF_ANIM",
    8: "LF_ANIM_OBJ", 9: "LF_L_TRACK", 10: "LF_L_TRACK_OBJ",
    11: "LF_VAR_CUBE", 12: "LF_CONE_VIEW", 13: "LF_HIT_BY", 14: "LF_ACTION",
    15: "LF_VAR_GAME", 16: "LF_LIFE_POINT", 17: "LF_LIFE_POINT_OBJ",
    18: "LF_NB_LITTLE_KEYS", 19: "LF_NB_GOLD_PIECES",
    20: "LF_COMPORTEMENT_HERO", 21: "LF_CHAPTER", 22: "LF_DISTANCE_3D",
    23: "LF_MAGIC_LEVEL", 24: "LF_MAGIC_POINT", 25: "LF_USE_INVENTORY",
    26: "LF_CHOICE", 27: "LF_FUEL", 28: "LF_CARRY_BY", 29: "LF_CDROM",
    30: "LF_ECHELLE", 31: "LF_RND", 32: "LF_RAIL", 33: "LF_BETA",
    34: "LF_BETA_OBJ", 35: "LF_CARRY_OBJ_BY", 36: "LF_ANGLE",
    37: "LF_DISTANCE_MESSAGE", 38: "LF_HIT_OBJ_BY", 39: "LF_REAL_ANGLE",
    40: "LF_DEMO", 41: "LF_COL_DECORS", 42: "LF_COL_DECORS_OBJ",
    43: "LF_PROCESSOR", 44: "LF_OBJECT_DISPLAYED", 45: "LF_ANGLE_OBJ",
}

# (operand-byte-count, DoTest result type). `DoFuncLife()` starts each call as
# RET_S8 and selectively promotes individual LF forms to RET_U8 or RET_S16;
# these are semantic types, not merely byte widths.  In particular, RET_U8
# comparisons must retain values 128..255 rather than being sign-extended.
LF_FORMS = {
    0: (0, "s8"), 1: (1, "s8"), 2: (1, "s16"), 3: (0, "s8"),
    4: (1, "s8"), 5: (0, "s8"), 6: (1, "s8"), 7: (0, "s16"),
    8: (1, "s16"), 9: (0, "u8"), 10: (1, "u8"), 11: (1, "u8"),
    12: (1, "s16"), 13: (0, "s8"), 14: (0, "s8"), 15: (1, "s16"),
    16: (0, "s16"), 17: (1, "s16"), 18: (0, "s8"), 19: (0, "s16"),
    20: (0, "s8"), 21: (0, "s8"), 22: (1, "s16"), 23: (0, "s8"),
    24: (0, "s8"), 25: (1, "s8"), 26: (0, "s16"), 27: (0, "s16"),
    28: (0, "s8"), 29: (0, "s8"), 30: (1, "s8"), 31: (1, "u8"),
    32: (1, "s8"), 33: (0, "s16"), 34: (1, "s16"), 35: (1, "s8"),
    36: (1, "s16"), 37: (1, "s16"), 38: (1, "s8"), 39: (1, "s16"),
    40: (0, "s8"), 41: (0, "u8"), 42: (1, "s8"), 43: (0, "s8"),
    44: (1, "s8"), 45: (1, "s16"),
}

TEST_NAMES = {0: "==", 1: ">", 2: "<", 3: ">=", 4: "<=", 5: "!="}

# Fixed LM operands. Conditional, branch and dynamic instructions are decoded
# separately below; values absent here are zero-operand instructions.
LM_FIXED = {
    10: 1, 17: 1, 18: 2, 19: 2, 20: 3, 21: 2, 22: 1, 23: 2, 24: 3,
    25: 2, 26: 1, 29: 1, 30: 1, 31: 2, 32: 1, 33: 2, 34: 3, 36: 3,
    37: 1, 40: 2, 44: 3, 46: 1, 47: 2, 48: 2, 49: 2, 50: 2, 51: 1,
    52: 1, 53: 1, 54: 1, 56: 1, 57: 2, 58: 1, 59: 1, 60: 1, 61: 2,
    62: 2, 63: 2, 65: 1, 67: 1, 68: 2, 69: 2, 70: 1, 71: 1, 72: 1,
    73: 1, 74: 1, 75: 1, 76: 2, 77: 2, 78: 2, 80: 2, 81: 1, 83: 1,
    84: 2, 85: 1, 86: 5, 87: 3, 88: 2, 89: 1, 90: 1, 91: 3, 92: 1,
    95: 2, 96: 1, 99: 2, 100: 1, 101: 1, 102: 1, 103: 1, 104: 3,
    107: 2, 108: 1, 109: 2, 110: 2, 111: 2, 119: 2, 122: 2, 123: 2,
    124: 2, 125: 2, 126: 3, 127: 1, 128: 3, 129: 3, 130: 2, 131: 2,
    133: 2, 136: 2, 137: 1, 138: 1, 139: 1, 140: 1, 145: 2, 146: 2,
    147: 2, 148: 2, 150: 1, 151: 5, 152: 7, 153: 2, 154: 5,
}
ZERO_OPERAND = set(LM_NAMES) - set(LM_FIXED) - set([2, 3, 4, 12, 13, 14, 15, 27, 28, 55, 64, 112, 113, 114, 115, 117])


class ParseError(Exception):
    pass


class Cursor(object):
    def __init__(self, data, label):
        self.data = data
        self.label = label
        self.pos = 0

    def need(self, count, what):
        if count < 0 or self.pos + count > len(self.data):
            raise ParseError("%s: truncated %s at %d (need %d, size %d)" %
                             (self.label, what, self.pos, count, len(self.data)))

    def u8(self, what="u8"):
        self.need(1, what)
        out = self.data[self.pos]
        self.pos += 1
        return out

    def s16(self, what="s16"):
        self.need(2, what)
        out = struct.unpack_from("<h", self.data, self.pos)[0]
        self.pos += 2
        return out

    def u16(self, what="u16"):
        self.need(2, what)
        out = struct.unpack_from("<H", self.data, self.pos)[0]
        self.pos += 2
        return out

    def u32(self, what="u32"):
        self.need(4, what)
        out = struct.unpack_from("<I", self.data, self.pos)[0]
        self.pos += 4
        return out

    def take(self, count, what):
        self.need(count, what)
        out = self.data[self.pos:self.pos + count]
        self.pos += count
        return out


def import_hqr():
    spec = importlib.util.spec_from_file_location("life_scene_hqr", HQR_INSPECT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def life_error(scene, actor, offset, message):
    return ParseError("scene %d actor %d life+%d: %s" % (scene, actor, offset, message))


def read_life_u8(data, pc, scene, actor, what):
    if pc >= len(data):
        raise life_error(scene, actor, pc, "truncated %s" % what)
    return data[pc], pc + 1


def read_life_s16(data, pc, scene, actor, what):
    if pc + 2 > len(data):
        raise life_error(scene, actor, pc, "truncated %s" % what)
    return struct.unpack_from("<h", data, pc)[0], pc + 2


def read_c_string_end(data, pc, scene, actor):
    end = data.find(b"\0", pc)
    if end < 0:
        raise life_error(scene, actor, pc, "LM_PLAY_ACF string has no NUL terminator")
    return end + 1


def parse_lf(data, pc, scene, actor):
    """Consume a nested LF expression; return its semantic descriptor."""
    offset = pc
    opcode, pc = read_life_u8(data, pc, scene, actor, "LF opcode")
    if opcode not in LF_FORMS:
        raise life_error(scene, actor, offset, "unknown LF opcode %d" % opcode)
    operand_bytes, result_width = LF_FORMS[opcode]
    operands = []
    for index in range(operand_bytes):
        value, pc = read_life_u8(data, pc, scene, actor, "LF operand")
        operands.append(value)
    return {
        "opcode": opcode,
        "name": LF_NAMES[opcode],
        "life_offset": offset,
        "operands": operands,
        "result_width": result_width,
    }, pc


def parse_test(data, pc, scene, actor, result_type):
    test, pc = read_life_u8(data, pc, scene, actor, "Life comparison")
    if test not in TEST_NAMES:
        raise life_error(scene, actor, pc - 1, "unknown Life comparison %d" % test)
    if result_type == "s16":
        value, pc = read_life_s16(data, pc, scene, actor, "S16 Life comparison value")
    else:
        raw, pc = read_life_u8(data, pc, scene, actor, "S8 Life comparison value")
        value = raw if result_type == "u8" else raw - 256 if raw > 127 else raw
    return {"operator": TEST_NAMES[test], "value": value,
            "value_type": result_type}, pc


def event_base(scene, actor, offset):
    return {
        "scene": scene,
        "cube": scene,
        "actor": actor,
        "actor_role": "hero" if actor == 0 else "non-hero",
        "life_offset": offset,
        "provenance": "SCENE.HQR -> LoadScene layout -> GERELIFE.CPP semantic decoder",
    }


def add_lf_event(events, scene, actor, lf, condition, context, instruction_offset):
    if lf["opcode"] == LF_COMPORTEMENT_HERO:
        row = event_base(scene, actor, lf["life_offset"])
        row.update({"kind": "LF_COMPORTEMENT_HERO", "condition": condition, "context": context,
                    "instruction_offset": instruction_offset})
        events.append(row)
    elif lf["opcode"] == LF_CONE_VIEW and lf["operands"] == [0]:
        row = event_base(scene, actor, lf["life_offset"])
        row.update({"kind": "C_DISCRET_SENSITIVE_LF_CONE_VIEW", "condition": condition,
                    "context": context, "subject_actor": 0,
                    "instruction_offset": instruction_offset})
        events.append(row)


def consume_branch(data, pc, scene, actor, branches, lm_name):
    target, pc = read_life_s16(data, pc, scene, actor, "%s branch target" % lm_name)
    if target < 0 or target >= len(data):
        raise life_error(scene, actor, pc - 2, "%s target %d outside Life script" % (lm_name, target))
    branches.append({"from": pc - 2, "lm": lm_name, "target": target})
    return pc, target


TERMINAL_LM = set([0, 11, 35, 38, 41, 97, 98, 105])
CONDITIONAL_BRANCH_LM = set([12, 13, 14, 55, 112, 114, 115])
UNCONDITIONAL_BRANCH_LM = set([2, 3, 4, 15, 117])


def switch_key(state):
    """Return the full source-visible identity of a live LM_SWITCH state."""
    if state is None:
        return None
    lf = state["lf"]
    return (state["actor"], state["offset"], lf["opcode"], tuple(lf["operands"]),
            lf["result_width"])


def decode_instruction(data, scene, actor, offset, live_switch):
    """Decode exactly one reachable instruction at *offset*.

    This deliberately does not search for a later opcode.  DoLife starts at
    OffsetLife and advances sequentially until a terminal or an explicit
    transfer; every other entry is created only by a source-visible branch or
    SET_COMPORTEMENT write.  That keeps physical bytes after a terminal
    unentered unless the game can address them.
    """
    pc = offset
    opcode, pc = read_life_u8(data, pc, scene, actor, "LM opcode")
    if opcode not in LM_NAMES:
        raise life_error(scene, actor, offset, "unknown LM opcode %d" % opcode)
    name = LM_NAMES[opcode]
    events = []
    branch_target = None
    branch_kind = "none"
    local_entry = None
    cross_entry = None
    terminal = opcode in TERMINAL_LM
    outgoing_switch = live_switch

    if opcode == LM_COMPORTEMENT_HERO:
        value, pc = read_life_u8(data, pc, scene, actor, "LM_COMPORTEMENT_HERO value")
        row = event_base(scene, actor, offset)
        row.update({"kind": "LM_COMPORTEMENT_HERO", "value": value,
                    "is_c_discret": value == C_DISCRET,
                    "opcode": LM_COMPORTEMENT_HERO})
        events.append(row)

    # Environment metadata chooses a source-grounded storm probe. It is
    # deliberately not proof that a screenshot contains a lightning flash.
    elif opcode in (LM_ECLAIR, LM_PLUIE):
        value, pc = read_life_u8(data, pc, scene, actor, "%s value" % name)
        row = event_base(scene, actor, offset)
        row.update({"kind": name, "value": value, "opcode": opcode})
        events.append(row)

    elif opcode in (12, 13, 14, 55, 112, 2, 4):
        lf, pc = parse_lf(data, pc, scene, actor)
        condition, pc = parse_test(data, pc, scene, actor, lf["result_width"])
        add_lf_event(events, scene, actor, lf, condition, name, offset)
        pc, branch_target = consume_branch(data, pc, scene, actor, [], name)
        branch_kind = "unconditional" if opcode in (2, 4) else "conditional"

    elif opcode == 113:  # LM_SWITCH stores one live typed DoTest result.
        lf, pc = parse_lf(data, pc, scene, actor)
        add_lf_event(events, scene, actor, lf,
                     {"operator": "switch", "value": None, "value_type": lf["result_width"]},
                     name, offset)
        outgoing_switch = {"actor": actor, "offset": offset, "lf": lf}

    elif opcode in (114, 115):  # LM_OR_CASE / LM_CASE use the live switch type.
        if live_switch is None:
            raise life_error(scene, actor, offset, "%s has no live LM_SWITCH" % name)
        pc, branch_target = consume_branch(data, pc, scene, actor, [], name)
        condition, pc = parse_test(data, pc, scene, actor,
                                   live_switch["lf"]["result_width"])
        add_lf_event(events, scene, actor, live_switch["lf"], condition, name, offset)
        branch_kind = "conditional"

    elif opcode in (3, 15, 117):  # LM_OFFSET, LM_ELSE, LM_BREAK
        pc, branch_target = consume_branch(data, pc, scene, actor, [], name)
        branch_kind = "unconditional"

    elif opcode == 33:  # LM_SET_COMPORTEMENT writes this actor's OffsetLife.
        target, pc = read_life_s16(data, pc, scene, actor, "LM_SET_COMPORTEMENT target")
        if target < 0 or target >= len(data):
            raise life_error(scene, actor, offset,
                             "LM_SET_COMPORTEMENT target %d outside Life script" % target)
        local_entry = {"from": offset, "lm": name, "target": target}

    elif opcode == 34:  # LM_SET_COMPORTEMENT_OBJ writes another actor's OffsetLife.
        target_actor, pc = read_life_u8(data, pc, scene, actor,
                                         "LM_SET_COMPORTEMENT_OBJ actor")
        target, pc = read_life_s16(data, pc, scene, actor,
                                   "LM_SET_COMPORTEMENT_OBJ target")
        if target < 0:
            raise life_error(scene, actor, offset,
                             "LM_SET_COMPORTEMENT_OBJ target %d is negative" % target)
        cross_entry = {"from": offset, "lm": name, "target_actor": target_actor,
                       "target": target}

    elif opcode == 64:  # LM_PLAY_ACF: in-script NUL-terminated filename.
        pc = read_c_string_end(data, pc, scene, actor)

    elif opcode in (27, 28):  # LM_SET_DIR{,_OBJ}; some moves have a point index.
        if opcode == 28:
            _, pc = read_life_u8(data, pc, scene, actor, "LM_SET_DIR_OBJ actor")
        move, pc = read_life_u8(data, pc, scene, actor, "LM_SET_DIR move")
        if move in (2, 6, 9, 10, 11):
            _, pc = read_life_u8(data, pc, scene, actor, "LM_SET_DIR movement point")

    elif opcode in LM_FIXED:
        count = LM_FIXED[opcode]
        if pc + count > len(data):
            raise life_error(scene, actor, offset, "%s is truncated" % name)
        pc += count

    elif opcode not in ZERO_OPERAND:
        raise life_error(scene, actor, offset, "no operand form for %s" % name)

    if opcode == 118:
        # COMMON.H names this byte, but DoLife has no LM_END_SWITCH case, and it
        # must not be treated as a scope close merely because the source names it
        # that way -- that would invent VM behaviour.
        #
        # What the VM does with it is nonetheless decidable, and it is nothing.
        # DoLife is `while (flag != -1) { switch (*PtrPrg++) { ... } }`
        # (GERELIFE.CPP:789-2518) and that switch carries NO `default:` label
        # anywhere in its body. The opcode byte is consumed by the switch
        # *expression*, so a value matching no case skips the body entirely and
        # the loop decodes the following byte: one byte, no state change, linear
        # continuation. That is C++ switch semantics over a confirmed-absent
        # default, not an assumption about intent.
        #
        # Modelling it so is strictly more faithful than failing closed, because
        # it is what the shipped interpreter executes. The name's implied
        # scope-close is deliberately NOT modelled: ExeSwitch is a single
        # per-actor slot with no stack and no scope (GERELIFE.CPP:1178-1201), so
        # this byte leaves the live switch exactly as it was, and no consumer may
        # read it as ending one.
        pass
    if terminal:
        outgoing_switch = None
    return {"start": offset, "end": pc, "name": name, "opcode": opcode,
            "terminal": terminal, "branch_target": branch_target,
            "branch_kind": branch_kind, "outgoing_switch": outgoing_switch,
            "events": events, "local_entry": local_entry, "cross_entry": cross_entry}


class ActorFlow(object):
    """Reachable instruction intervals and semantic state for one actor."""
    def __init__(self, data, scene, actor):
        self.data = data
        self.scene = scene
        self.actor = actor
        self.instructions = {}
        self.intervals = []
        self.entry_state = {}
        self.events = []
        self.branches = []
        self.error = None

    def fail(self, offset, message):
        if self.error is None:
            self.error = life_error(self.scene, self.actor, offset, message)
            self.events = []
        return self.error

    def _inside_interval(self, offset):
        for start, end in self.intervals:
            if start < offset < end:
                return start, end
        return None

    def queue_entry(self, offset, state, from_offset, reason, pending):
        if self.error is not None:
            return
        if offset < 0 or offset >= len(self.data):
            self.fail(from_offset, "%s target %d outside Life script" % (reason, offset))
            return
        known = self.entry_state.get(offset)
        key = switch_key(state)
        if known is not None or offset in self.entry_state:
            if known != key:
                self.fail(offset, "conflicting live LM_SWITCH state at one instruction boundary")
            return
        containing = self._inside_interval(offset)
        if containing is not None:
            self.fail(from_offset,
                      "%s target %d is inside decoded instruction %d..%d, not a boundary" %
                      (reason, offset, containing[0], containing[1] - 1))
            return
        self.entry_state[offset] = key
        pending.append((self.actor, offset, state, from_offset, reason))

    def add_instruction(self, instruction):
        for start, end in self.intervals:
            if instruction["start"] < end and instruction["end"] > start:
                self.fail(instruction["start"],
                          "decoded instruction %d..%d overlaps instruction %d..%d; entry is not a boundary" %
                          (instruction["start"], instruction["end"] - 1, start, end - 1))
                return
        for entry in self.entry_state:
            if instruction["start"] < entry < instruction["end"]:
                self.fail(entry,
                          "entry target %d falls inside decoded instruction %d..%d, not a boundary" %
                          (entry, instruction["start"], instruction["end"] - 1))
                return
        self.instructions[instruction["start"]] = instruction
        self.intervals.append((instruction["start"], instruction["end"]))
        self.intervals.sort()
        self.events.extend(instruction["events"])
        if instruction["branch_target"] is not None:
            self.branches.append({"from": instruction["start"], "lm": instruction["name"],
                                  "target": instruction["branch_target"]})

    def result(self):
        if self.error is not None:
            return None
        covered = sum(end - start for start, end in self.intervals)
        return {"events": self.events, "branches": self.branches,
                "instructions": len(self.instructions),
                "unentered_bytes": len(self.data) - covered}


def decode_scene_lives(scene, scripts):
    """Disassemble the scene-level Life control-flow graph from real entries.

    This scanner's scope is a fresh Scene load plus source-visible direct
    entries. `DoLife()` starts every newly loaded actor at OffsetLife zero;
    branches and `LM_SET_COMPORTEMENT{,_OBJ}` provide the additional static
    entries. SAVE/RESTORE merely copies OffsetLife through MemoComportement
    (`GERELIFE.CPP:1985-2007`) inside that boundary. SAVEGAME.CPP can later
    restore arbitrary persisted OffsetLife and ExeSwitch state, so imported
    save-state entry values are deliberately not enumerated here. Bytes never
    reached by the bounded worklist are reported as unentered, not malformed.
    """
    flows = dict((actor, ActorFlow(life, scene, actor)) for actor, life in scripts)
    pending = []
    gaps = []
    for actor, flow in flows.items():
        flow.queue_entry(0, None, 0, "initial OffsetLife", pending)

    while pending:
        actor, offset, state, from_offset, reason = pending.pop()
        flow = flows[actor]
        if flow.error is not None or offset in flow.instructions:
            continue
        if switch_key(state) != flow.entry_state.get(offset):
            flow.fail(offset, "conflicting live LM_SWITCH state at one instruction boundary")
            continue
        try:
            instruction = decode_instruction(flow.data, scene, actor, offset, state)
        except ParseError as error:
            flow.fail(offset, str(error).split(": ", 1)[-1])
            continue
        flow.add_instruction(instruction)
        if flow.error is not None:
            continue

        outgoing = instruction["outgoing_switch"]
        if instruction["local_entry"] is not None:
            entry = instruction["local_entry"]
            flow.queue_entry(entry["target"], None, entry["from"], entry["lm"], pending)
        if instruction["cross_entry"] is not None:
            entry = instruction["cross_entry"]
            target_flow = flows.get(entry["target_actor"])
            if target_flow is None:
                flow.fail(entry["from"], "%s target actor %d has no Life blob" %
                          (entry["lm"], entry["target_actor"]))
                continue
            target_flow.queue_entry(entry["target"], None, entry["from"],
                                    "%s from actor %d" % (entry["lm"], actor), pending)
        if instruction["terminal"]:
            continue
        if instruction["branch_target"] is not None:
            flow.queue_entry(instruction["branch_target"], outgoing, instruction["start"],
                             instruction["name"], pending)
        if instruction["branch_kind"] != "unconditional":
            if instruction["end"] >= len(flow.data):
                flow.fail(instruction["start"], "%s falls off script without terminal" %
                          instruction["name"])
            else:
                flow.queue_entry(instruction["end"], outgoing, instruction["start"],
                                 "%s fallthrough" % instruction["name"], pending)

    decoded = {}
    for actor in sorted(flows):
        result = flows[actor].result()
        if result is None:
            error = flows[actor].error
            gaps.append({"scene": scene, "actor": actor, "life_offset": None,
                         "reason": str(error).split(": ", 1)[-1]})
        else:
            decoded[actor] = result
    return decoded, gaps


def decode_life(data, scene, actor):
    """Single-actor convenience decoder used by synthetic fixtures."""
    decoded, gaps = decode_scene_lives(scene, [(actor, data)])
    if gaps:
        raise ParseError(gaps[0]["reason"])
    return decoded[actor]


def parse_scene(blob, scene):
    """Read the exact LoadScene prefix through all actor Life slices."""
    c = Cursor(blob, "scene %d" % scene)
    for _ in range(6):
        c.u8("INFO_WORLD")
    c.u8("AMBIANCE count")
    for _ in range(24):
        c.s16("AMBIANCE S16")
    c.u8("cube jingle")

    for _ in range(3):
        c.s16("HERO_START")
    hero_track_len = c.u16("hero track size")
    c.take(hero_track_len, "hero track")
    hero_life_len = c.u16("hero Life size")
    hero_life = c.take(hero_life_len, "hero Life")
    scripts = [(0, hero_life)]

    object_count = c.u16("OBJECT count")
    if object_count < 1:
        raise ParseError("scene %d: OBJECT count %d is invalid" % (scene, object_count))
    for actor in range(1, object_count):
        flags = c.u32("OBJECT flags")
        c.s16("OBJECT 3D file")
        c.u8("OBJECT body")
        c.u16("OBJECT animation")
        c.s16("OBJECT sprite")
        for _ in range(3):
            c.s16("OBJECT position")
        c.u8("OBJECT hit force")
        c.u16("OBJECT options")
        c.s16("OBJECT beta")
        c.s16("OBJECT rotation speed")
        c.u8("OBJECT move")
        for _ in range(4):
            c.s16("OBJECT info")
        c.s16("OBJECT bonus count")
        c.u8("OBJECT colour")
        if flags & ANIM_3DS:
            c.u32("OBJECT 3DS animation")
            c.s16("OBJECT 3DS fps")
        c.u8("OBJECT armour")
        c.u8("OBJECT life points")
        track_len = c.u16("OBJECT track size")
        c.take(track_len, "OBJECT track")
        life_len = c.u16("OBJECT Life size")
        scripts.append((actor, c.take(life_len, "OBJECT Life")))

    # The tail is zones/tracks/patches and is irrelevant to Life ownership;
    # LoadScene consumes it later. Actor slices must end before it.
    return scripts, object_count - 1


def audit(path):
    hqr = import_hqr()
    entries, packed = hqr.entries(path)
    present = [entry for entry in entries if entry[2] is not None]
    facts = {"slots": len(entries), "present": len(present), "scenes": 0,
             "nonhero_actors": 0, "life_scripts": 0, "life_bytes": 0,
             "decoded_instructions": 0, "branches": 0, "unentered_bytes": 0}
    events = []
    gaps = []
    for scene in range(EXPECTED["scenes"]):
        entry = entries[scene + 1]
        if entry[2] is None:
            gaps.append({"scene": scene, "actor": None, "life_offset": None,
                         "reason": "SCENE.HQR slot %d is empty" % (scene + 1)})
            continue
        _, offset, size, csize, method = entry
        try:
            blob = hqr.decompress_entry(packed, offset, size, csize, method)
            scripts, nonhero_count = parse_scene(blob, scene)
            facts["scenes"] += 1
            facts["nonhero_actors"] += nonhero_count
        except (IndexError, ParseError, struct.error) as error:
            gaps.append({"scene": scene, "actor": None, "life_offset": None,
                         "reason": str(error)})
            continue
        for actor, life in scripts:
            facts["life_scripts"] += 1
            facts["life_bytes"] += len(life)
        decoded, scene_gaps = decode_scene_lives(scene, scripts)
        gaps.extend(scene_gaps)
        for value in decoded.values():
            facts["decoded_instructions"] += value["instructions"]
            facts["branches"] += len(value["branches"])
            facts["unentered_bytes"] += value["unentered_bytes"]
            events.extend(value["events"])
    mismatches = []
    for key, expected in EXPECTED.items():
        if facts[key] != expected:
            mismatches.append("%s=%d (expected %d)" % (key, facts[key], expected))
    return facts, events, gaps, mismatches


def markdown_report(path, facts, events, gaps, mismatches):
    lines = [
        "# P0 scanner-reported Scene Life audit",
        "",
        "Generated by `engine/scripts/dev/life_scene_audit.py` from `data/SCENE.HQR`. The scanner imports `hqr_inspect.py` for canonical HQR decompression and follows `LoadScene` in `SOURCES/DISKFUNC.CPP`; it emits no raw Life bytes.",
        "",
        "## Coverage",
        "",
        "| Field | Value |",
        "|---|---:|",
    ]
    for key in ("slots", "present", "scenes", "nonhero_actors", "life_scripts", "life_bytes", "decoded_instructions", "branches", "unentered_bytes"):
        lines.append("| %s | %d |" % (key.replace("_", " "), facts[key]))
    lines.append("| scope | %s |" % SAVED_STATE_EXTERNAL_ENTRY_BOUNDARY["scope"])
    lines.append("| status | %s |" % ("SCANNER-REPORTED; ROOT GAPS" if gaps or mismatches else "SCANNER-REPORTED; NO ROOT GAP"))
    lines.extend(["", "## Semantic events", ""])
    if not events:
        lines.append("No semantic events were decoded from complete scripts.")
    else:
        lines.extend(["| Kind | Scene/cube | Actor | Life offset | Decoded value or condition | Provenance |",
                      "|---|---:|---|---:|---|---|"])
        for event in events:
            if event["kind"] == "LM_COMPORTEMENT_HERO":
                detail = "value=%d%s" % (event["value"], " (C_DISCRET)" if event["is_c_discret"] else "")
            elif event["kind"] in ("LM_ECLAIR", "LM_PLUIE"):
                detail = "value=%d" % event["value"]
            else:
                condition = event["condition"]
                if condition["operator"] == "switch":
                    detail = "switch expression"
                else:
                    detail = "%s %s" % (condition["operator"], condition["value"])
            lines.append("| %s | %d | %d (%s) | %d | %s | semantic LM/LF decode |" %
                         (event["kind"], event["scene"], event["actor"], event["actor_role"],
                          event["life_offset"], detail))
    lines.extend(["", "## Root decoding gaps", ""])
    if not gaps and not mismatches:
        lines.append("None within the scanner's fresh-start/direct-entry structural boundary. This is not an imported-save inventory.")
    else:
        lines.append("Structural scene/script totals are counted before semantic decoding. "
                     "Each listed script is excluded from semantic-event inventory after its first "
                     "unsound control-flow/type condition; no fallback rows are guessed. "
                     "Unentered bytes are not decoded as instructions and are reported only by the "
                     "coverage counter above.")
        for mismatch in mismatches:
            lines.append("- structural mismatch: %s" % mismatch)
        for gap in gaps:
            lines.append("- scene=%s actor=%s offset=%s: %s" %
                         (gap["scene"], gap["actor"], gap["life_offset"], gap["reason"]))
    lines.extend(["", "## External saved-state entry boundary", "",
                  "`SAVEGAME.CPP:1459-1473` and `:1732-1746` restore each actor's persisted `OffsetLife` and raw `ExeSwitch` record. Those values can originate outside a fresh scene/direct-entry traversal, and this static scanner does not safely enumerate arbitrary or imported save values. Events above are therefore scanner-reported fresh-start/direct-entry structural evidence, not an exhaustive saved-game semantic inventory.",
                  "", "## Parser provenance", "",
                  "- LM and LF opcode values: `SOURCES/COMMON.H`.",
                  "- Operand widths, typed `DoTest` values, and signed Life-relative targets: `SOURCES/GERELIFE.CPP`.",
                  "- Scene/actor layout: `SOURCES/DISKFUNC.CPP:LoadScene()`.",
                  "- Reachability model: every actor starts at offset 0; the worklist follows sequential fallthrough, signed conditional/unconditional branches, and `LM_SET_COMPORTEMENT{,_OBJ}` offsets. `LM_SUICIDE`, `LM_GAME_OVER`, `LM_THE_END`, and `LM_BRUTAL_EXIT` are terminals because their `DoLife` handlers set `flag = -1`; unentered trailing bytes are not interpreted as Life instructions.",
                  "- Scene-level behaviour entries: `LM_SET_COMPORTEMENT` writes the owning actor and `LM_SET_COMPORTEMENT_OBJ` writes `ListObjet[num].OffsetLife` (`GERELIFE.CPP:988-1000`); a target that overlaps a decoded instruction operand is rejected, while a target after a terminal is decoded as a separately entered block.",
                  "- Saved behaviour boundary: SAVE/RESTORE{,_OBJ} copy an actor's `OffsetLife`/`MemoComportement` (`GERELIFE.CPP:1985-2007`) within a fresh/direct-entry traversal. `SAVEGAME.CPP` restores `OffsetLife` and `ExeSwitch` from persisted data, which is an explicitly separate external-entry boundary rather than a guessed static entry set.",
                  "- `LM_END_SWITCH` (118) is named in `COMMON.H` but has no `DoLife` interpreter case, and `DoLife`'s `switch (*PtrPrg++)` carries no `default:` label anywhere in its body (`GERELIFE.CPP:789-2518`). A value matching no case therefore consumes exactly the opcode byte, executes nothing, and the enclosing `while (flag != -1)` decodes the next byte: a one-byte no-op with linear continuation. The scanner models that, because it is what the shipped interpreter executes. It does NOT model the name's implied scope-close -- `ExeSwitch` is a single per-actor slot with no stack and no scope (`GERELIFE.CPP:1178-1201`), so the byte leaves the live switch untouched.",
                  "- C_DISCRET is value 3 (`SOURCES/COMMON.H`); `LF_CONE_VIEW` with subject actor 0 is recorded because `DoFuncLife()` branches on the hero behaviour."])
    return "\n".join(lines) + "\n"


def selftest():
    # LM 30 must be decoded only at an LM boundary. LF_ECHELLE is also byte 30;
    # treating every 0x1e as a writer was the rejected raw-byte approach.
    overlap = bytes([30, 0, 12, 30, 7, 0, 1, 9, 0, 0])
    decoded = decode_life(overlap, 0, 0)
    writes = [row for row in decoded["events"] if row["kind"] == "LM_COMPORTEMENT_HERO"]
    assert len(writes) == 1 and writes[0]["value"] == 0

    # Branches are signed, Life-relative S16 operands, not raw instruction bytes.
    branches = bytes([12, 20, 0, 3, 11, 0, 30, 2, 3, 13, 0, 30, 0, 0])
    decoded = decode_life(branches, 0, 0)
    assert decoded["branches"][0]["target"] == 11
    assert any(row["kind"] == "LF_COMPORTEMENT_HERO" for row in decoded["events"])

    try:
        decode_life(bytes([30]), 0, 0)
        raise AssertionError("truncated LM_COMPORTEMENT_HERO was accepted")
    except ParseError:
        pass

    for name, malformed in (
            ("missing terminal", bytes([30, 0])),
            # The IF target lands at byte 7, the value operand of LM 30.
            ("branch into operand", bytes([12, 20, 0, 3, 7, 0, 30, 2, 0])),
            ("CASE without live switch", bytes([115, 5, 0, 0, 0, 0])),
    ):
        try:
            decode_life(malformed, 0, 0)
            raise AssertionError("%s was accepted" % name)
        except ParseError:
            pass

    # 118 has no DoLife case and DoLife's switch has no default, so the VM
    # consumes the byte, does nothing, and decodes the next one: two
    # instructions here (the no-op and the terminal), no gap, no unentered byte.
    endswitch = decode_life(bytes([118, 0]), 0, 0)
    assert endswitch["instructions"] == 2, endswitch["instructions"]
    assert endswitch["unentered_bytes"] == 0, endswitch["unentered_bytes"]

    # It must not be read as closing a switch scope: a CASE reached with no live
    # LM_SWITCH is still rejected even when a 118 precedes it.
    try:
        decode_life(bytes([118, 115, 5, 0, 0, 0, 0]), 0, 0)
        raise AssertionError("CASE after a bare 118 was accepted without a live switch")
    except ParseError:
        pass

    # ...and it must not clear one either: ExeSwitch is untouched by this byte,
    # so a CASE still resolves against the switch opened before it. Decoding the
    # same script without the 118 must give the identical live-switch identity --
    # which is what fails if 118 ever starts clearing outgoing_switch.
    # Decoding at all is already the proof: were 118 to clear the live switch,
    # the CASE behind it would have none and this would raise. Comparing the
    # emitted LF events additionally pins that the CASE resolved against the
    # SAME switch expression, not merely against some switch.
    # LM_SWITCH(113) + LF_COMPORTEMENT_HERO(20), the byte under test, then a
    # CASE whose else-branch lands on the terminal.
    with_118 = decode_life(bytes([113, 20, 118, 115, 8, 0, 0, 3, 0]), 0, 0)
    without_118 = decode_life(bytes([113, 20, 115, 7, 0, 0, 3, 0]), 0, 0)
    assert with_118["instructions"] == without_118["instructions"] + 1, (
        with_118["instructions"], without_118["instructions"])
    # Same switch expression drives the CASE in both: identical event kinds and
    # conditions, differing only by the one byte's worth of offset shift.
    assert ([(e["kind"], e["condition"], e["context"]) for e in with_118["events"]]
            == [(e["kind"], e["condition"], e["context"]) for e in without_118["events"]]), (
        with_118["events"], without_118["events"])

    # A terminal stops this invocation. An unentered trailing byte is neither
    # a missing terminal nor a raw opcode to inventory.
    trailing = decode_life(bytes([0, 30]), 0, 0)
    assert trailing["instructions"] == 1 and trailing["unentered_bytes"] == 1

    # These handlers set DoLife's flag=-1. Their following bytes must remain
    # unentered just like LM_END, rather than being scanned as opcodes.
    for terminal in (38, 97, 98, 105):
        terminated = decode_life(bytes([terminal, 30, 0]), 0, 0)
        assert terminated["instructions"] == 1 and terminated["unentered_bytes"] == 2

    # SAVE/RESTORE_OBJ each consume their target object byte. The operands are
    # deliberately opcode-looking values so a zero-operand decode would invent
    # an LM instruction between them.
    save_restore_obj = decode_life(bytes([139, 30, 140, 30, 0]), 0, 0)
    assert save_restore_obj["instructions"] == 3 and save_restore_obj["unentered_bytes"] == 0

    # LF_VAR_CUBE returns RET_U8 in DoFuncLife.  Its comparison literal must
    # remain 255 rather than becoming the RET_S8 value -1.
    unsigned = bytes([12, 11, 0, 0, 255, 9, 0, 30, 0, 0])
    decoded_unsigned = decode_life(unsigned, 0, 0)
    unsigned_event = [row for row in decoded_unsigned["events"]
                      if row["kind"] == "LM_COMPORTEMENT_HERO"]
    assert unsigned_event and decoded_unsigned["branches"][0]["target"] == 9
    condition, end = parse_test(bytes([0, 255]), 0, 0, 0, "u8")
    assert end == 2 and condition["value"] == 255 and condition["value_type"] == "u8"

    # A terminal finishes one invocation, but a valid behaviour entry set by
    # LM_SET_COMPORTEMENT may begin a later labelled block in the same blob.
    # The scanner must inventory that block rather than blindly stopping at the
    # first LM_END; both block boundaries remain source-addressable.
    alternate_block = bytes([33, 4, 0, 0, 30, 1, 0])
    decoded_alternate = decode_life(alternate_block, 0, 0)
    assert [row["value"] for row in decoded_alternate["events"]
            if row["kind"] == "LM_COMPORTEMENT_HERO"] == [1]

    # LM_SET_COMPORTEMENT_OBJ writes another actor's OffsetLife. A later block
    # in actor 1 is therefore semantic even though actor 1's entry-0 block
    # terminates. SAVE/RESTORE_OBJ introduce no new offset beyond that explicit
    # source entry.
    cross_source = bytes([34, 1, 1, 0, 139, 1, 140, 1, 0])
    cross_target = bytes([0, 30, 7, 0])
    cross_decoded, cross_gaps = decode_scene_lives(0, [(0, cross_source), (1, cross_target)])
    assert not cross_gaps
    assert [row["value"] for row in cross_decoded[1]["events"]
            if row["kind"] == "LM_COMPORTEMENT_HERO"] == [7]

    # Offset 2 is the LM_COMPORTEMENT_HERO operand in actor 1, not an
    # instruction boundary. Actor 1's local SET makes that containing writer
    # reachable first, so the cross-actor entry must fail closed rather than
    # manufacture an instruction at the raw operand byte.
    bad_cross_source = bytes([34, 1, 2, 0, 0])
    bad_decoded, bad_cross_gaps = decode_scene_lives(
        0, [(0, bad_cross_source), (1, bytes([33, 1, 0, 0, 30, 7, 0]))])
    assert any("not a boundary" in gap["reason"] for gap in bad_cross_gaps)
    assert 1 not in bad_decoded

    # Two distinct same-width switches may not share one CASE boundary either.
    # DoLife keeps one ExeSwitch record; merging by width alone would silently
    # choose the wrong live expression for a CASE condition.
    conflicting_switches = bytes([
        12, 20, 0, 0, 11, 0,       # IF -> byte 11, else byte 6
        113, 20, 3, 17, 0,         # S8 switch -> shared CASE
        113, 13, 3, 17, 0,         # distinct S8 switch -> same CASE
        115, 22, 0, 0, 0, 0,
    ])
    try:
        decode_life(conflicting_switches, 0, 0)
        raise AssertionError("conflicting switch-state entry was accepted")
    except ParseError:
        pass

    # SAVEGAME restores both fields directly, so a static fresh-scene scan
    # must state its boundary rather than invent an imported-save entry set.
    assert SAVED_STATE_EXTERNAL_ENTRY_BOUNDARY["enumerable"] is False
    assert "OffsetLife" in SAVED_STATE_EXTERNAL_ENTRY_BOUNDARY["reason"]
    assert "ExeSwitch" in SAVED_STATE_EXTERNAL_ENTRY_BOUNDARY["reason"]

    first = decode_life(branches, 0, 0)
    second = decode_life(branches, 0, 0)
    assert first == second
    print("PASS: reachability worklist, LM/LF boundary, signed branch, local/cross-actor boundary targets, source terminals/unentered handling, SAVE/RESTORE_OBJ operands, full switch identity, 118 no-op preserving the live switch, saved-state boundary, truncation, deterministic decode")


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scene_hqr", nargs="?", help="path to SCENE.HQR")
    parser.add_argument("--output", help="write deterministic Markdown metadata report")
    parser.add_argument("--selftest", action="store_true", help="run synthetic decoder fixtures")
    args = parser.parse_args(argv)
    if args.selftest:
        selftest()
        return 0
    if not args.scene_hqr:
        parser.error("scene_hqr is required unless --selftest is used")
    facts, events, gaps, mismatches = audit(args.scene_hqr)
    report = markdown_report(args.scene_hqr, facts, events, gaps, mismatches)
    if args.output:
        with open(args.output, "w", encoding="utf-8", newline="\n") as handle:
            handle.write(report)
    else:
        sys.stdout.write(report)
    return 0 if not gaps and not mismatches else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
