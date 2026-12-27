#!/usr/bin/env python3
"""Translate NFS2SE.asm into the generated C++ game source.

The generator is self-contained: wrapper pointer annotations are stored in
this file and only the assembly plus the two C++ template files are read.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

# Calling convention constants used by extern annotations.
CDECL = 0
STDCALL = 1
WATCOM_FASTCALL = 2
CDECL_VARARG = 3

THIS_ARG_EXTERNS = {
    "DispatchMessageA_wrap",
    "iSNDdirectserve_",
    "DirectInputCreateA_wrap",
    "fetchTrackRecords",
}

COM_WRAPPERS = [
    "EnumDevices", "CreateDevice", "Release", "QueryInterface",
    "GetCapabilities", "SetProperty", "Acquire", "Unacquire",
    "GetDeviceState", "GetDeviceData", "SetDataFormat", "SetEventNotification",
    "SetCooperativeLevel", "GetObjectInfo", "CreateEffect",
    "SendForceFeedbackCommand", "Poll", "SetParameters", "Start", "Stop",
    "Download", "Unload",
]

# Argument kinds after `this`: I = int32, P = guest pointer, F = guest function handle.
COM_ARG_TYPES = {
    "EnumDevices": "IFPI", "CreateDevice": "PPP", "Release": "",
    "QueryInterface": "PP", "GetCapabilities": "P", "SetProperty": "PP",
    "Acquire": "", "Unacquire": "", "GetDeviceState": "IP",
    "GetDeviceData": "IPPI", "SetDataFormat": "P",
    "SetEventNotification": "P", "SetCooperativeLevel": "PI",
    "GetObjectInfo": "PII", "CreateEffect": "PPPP",
    "SendForceFeedbackCommand": "I", "Poll": "",
    "SetParameters": "PI", "Start": "II", "Stop": "",
    "Download": "", "Unload": "",
}

COM_METHODS = {
    "sub_421600": ["Acquire", "Acquire", "Acquire", "Acquire"],
    "sub_421710": ["SetCooperativeLevel", "SetCooperativeLevel", "SetCooperativeLevel"],
    "sub_4217F0": ["CreateDevice", "SetDataFormat", "QueryInterface", "Release", "Release", "Release"],
    "sub_421980": ["Unacquire", "Release", "Unacquire", "Release", "Release", "Unacquire", "Release"],
    "sub_421A50": ["Poll", "GetDeviceState"],
    "sub_421BD0": ["GetCapabilities", "GetObjectInfo", "GetObjectInfo"],
    "sub_421F10": ["EnumDevices"],
    "sub_421FA0": ["Unacquire", "Unacquire", "Unacquire", "Unacquire"],
    "sub_422060": ["GetDeviceData"],
    "sub_4222F0": ["GetDeviceData"],
    "sub_422380": ["CreateDevice", "SetDataFormat", "SetEventNotification", "SetProperty"],
    "sub_4225C0": ["Download", "SetParameters", "Download"],
    "sub_4228F0": ["Unload"],
    "sub_422910": ["SendForceFeedbackCommand"],
    "sub_422980": ["Stop"],
    "sub_4229B0": ["Start"],
    "sub_422A34": ["CreateEffect", "Unload"],
    "sub_422D60": ["Unload", "SetProperty", "Download"],
    "sub_422E90": ["SendForceFeedbackCommand"],
    "sub_422EF0": ["SendForceFeedbackCommand"],
    "sub_422F60": ["SendForceFeedbackCommand"],
    "sub_422FC0": ["SendForceFeedbackCommand"],
    "sub_423020": ["SendForceFeedbackCommand"],
}

# Guest variables shared between wrapper threads whose accesses must be
# translated to compiler atomics.
ATOMIC_GUEST_VARIABLES = ("canRunWindowThread",)
ATOMIC_GUEST_ACCESSES = {
    "mov byte [canRunWindowThread],al": "\tstoreWindowThreadReady(canRunWindowThread, al); //mov\n",
    "mov byte [canRunWindowThread],0": "\tstoreWindowThreadReady(canRunWindowThread, 0); //mov\n",
    "cmp byte [canRunWindowThread],0": "\tcmp((int8_t)loadWindowThreadReady(canRunWindowThread), (int8_t)0); //cmp\n",
}

# Arguments that hold a game function handle rather than a data pointer.
FUNC_ARGS = {
    "WrapperCreateWindow": {0},
    "WrapperStartInThread": {0},
    "CreateThread_wrap": {2},  # <lpStartAddress is the real thread proc
    "iSNDdirectsetfunctions_wrap": {0, 4},
}

# Arguments that are arrays of guest handles: name -> (arg, count-arg).
HANDLE_ARRAY_ARGS = {
    "WaitForMultipleObjects_wrap": (1, 0),
}

EXTERNS = {
    "CloseHandle_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "CreateEventA_wrap": (4, STDCALL, frozenset(), frozenset((0,3,)), True, False),
    "CreateFileA_wrap": (7, STDCALL, frozenset(), frozenset((0,3,6,)), True, False),
    "CreateFileMappingA_wrap": (6, STDCALL, frozenset(), frozenset((0,1,5,)), True, False),
    "CreateThread_wrap": (6, STDCALL, frozenset(), frozenset((0,2,3,5,)), True, False),
    "DefWindowProcA_wrap": (4, STDCALL, frozenset(), frozenset((0,)), False, False),
    "Delay_wrap": (1, CDECL, frozenset(), frozenset(), False, True),
    "DeleteCriticalSection_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "DeleteFileA_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "DestroyWindow_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "DirectInputCreateA_wrap": (5, STDCALL, frozenset(), frozenset((1,3,4,)), False, False),
    "DispatchMessageA_wrap": (2, STDCALL, frozenset(), frozenset((1,)), False, False),
    "DuplicateHandle_wrap": (7, STDCALL, frozenset(), frozenset((0,1,2,3,)), False, False),
    "EnterCriticalSection_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "ExitProcess_wrap": (1, STDCALL, frozenset(), frozenset(), False, False),
    "FindClose_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "FindFirstFileA_wrap": (2, STDCALL, frozenset(), frozenset((0,1,)), True, False),
    "FindNextFileA_wrap": (2, STDCALL, frozenset(), frozenset((0,1,)), False, False),
    "GetCurrentDirectoryA_wrap": (2, STDCALL, frozenset(), frozenset((1,)), False, False),
    "GetCurrentProcess_wrap": (0, STDCALL, frozenset(), frozenset(), True, False),
    "GetCurrentThreadId_wrap": (0, STDCALL, frozenset(), frozenset(), False, False),
    "GetCurrentThread_wrap": (0, STDCALL, frozenset(), frozenset(), True, False),
    "GetFileSize_wrap": (2, STDCALL, frozenset(), frozenset((0,1,)), False, False),
    "GetKeyboardType_wrap": (1, STDCALL, frozenset(), frozenset(), False, False),
    "GetLastError_wrap": (0, STDCALL, frozenset(), frozenset(), False, False),
    "GetMessageA_wrap": (4, STDCALL, frozenset(), frozenset((0,1,)), False, False),
    "GetModuleHandleA_wrap": (1, STDCALL, frozenset(), frozenset((0,)), True, False),
    "GetSystemInfo_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "GetTicks_wrap": (0, STDCALL, frozenset(), frozenset(), False, False),
    "GlobalMemoryStatus_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "InitializeCriticalSection_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "LeaveCriticalSection_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "MapViewOfFile_wrap": (5, STDCALL, frozenset(), frozenset((0,)), True, False),
    "MessageBoxA_wrap": (4, STDCALL, frozenset(), frozenset((0,1,2,)), False, False),
    "PostMessageA_wrap": (4, STDCALL, frozenset(), frozenset((0,)), False, False),
    "ReadFile_wrap": (5, STDCALL, frozenset(), frozenset((0,1,3,4,)), False, False),
    "ResumeThread_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "SetCurrentDirectoryA_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "SetEndOfFile_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "SetEvent_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "SetFilePointer_wrap": (4, STDCALL, frozenset(), frozenset((0,2,)), False, False),
    "SetThreadPriority_wrap": (2, STDCALL, frozenset(), frozenset((0,)), False, False),
    "TerminateThread_wrap": (2, STDCALL, frozenset(), frozenset((0,)), False, False),
    "UnmapViewOfFile_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "WSACleanup_wrap": (0, STDCALL, frozenset(), frozenset(), False, False),
    "WSAFDIsSet_wrap": (2, STDCALL, frozenset(), frozenset((1,)), False, False),
    "WSAGetLastError_wrap": (0, STDCALL, frozenset(), frozenset(), False, False),
    "WSAStartup_wrap": (2, STDCALL, frozenset(), frozenset((1,)), False, False),
    "WaitForMultipleObjects_wrap": (4, STDCALL, frozenset(), frozenset((1,)), False, False),
    "WrapperCreateWindow": (1, STDCALL, frozenset(), frozenset((0,)), True, False),
    "WrapperInit": (0, STDCALL, frozenset(), frozenset(), False, False),
    "WrapperStartInThread": (1, STDCALL, frozenset(), frozenset((0,)), False, True),
    "WriteFile_wrap": (5, STDCALL, frozenset(), frozenset((0,1,3,4,)), False, False),
    "accept_wrap": (3, STDCALL, frozenset(), frozenset((1,2,)), False, False),
    "bind_wrap": (3, STDCALL, frozenset(), frozenset((1,)), False, False),
    "calloc_wrap": (2, CDECL, frozenset(), frozenset(), True, False),
    "closesocket_wrap": (1, STDCALL, frozenset(), frozenset(), False, False),
    "cockpit_adjust_camera_wrap": (1, CDECL, frozenset(), frozenset((0,)), False, False),
    "cockpit_draw_wrap": (0, CDECL, frozenset(), frozenset(), False, False),
    "cockpit_mirror_target_wrap": (1, CDECL, frozenset(), frozenset(), False, False),
    "cockpit_preload_wrap": (2, CDECL, frozenset(), frozenset(), False, False),
    "cockpit_prepare_wrap": (12, CDECL, frozenset(), frozenset((10,)), False, False),
    "connect_wrap": (3, STDCALL, frozenset(), frozenset((1,)), False, False),
    "convertGlideShape_wrap": (5, CDECL, frozenset(), frozenset((0,1,2,3,)), False, True),
    "fclose_wrap": (1, CDECL, frozenset(), frozenset((0,)), False, False),
    "fetchTrackRecords": (3, WATCOM_FASTCALL, frozenset(), frozenset(), False, False),
    "fopen_wrap": (2, WATCOM_FASTCALL, frozenset(), frozenset((0,1,)), True, False),
    "free_wrap": (1, CDECL, frozenset(), frozenset((0,)), False, True),
    "fscanf_wrap": (2, CDECL_VARARG, frozenset(), frozenset((0,1,)), False, False),
    "gethostbyname_wrap": (1, STDCALL, frozenset(), frozenset((0,)), True, False),
    "gethostname_wrap": (2, STDCALL, frozenset(), frozenset((0,)), False, False),
    "getLanguage_wrap": (0, CDECL, frozenset(), frozenset(), False, False),
    "getsockname_wrap": (3, STDCALL, frozenset(), frozenset((1,2,)), False, False),
    "widescreen_scale_wrap": (1, CDECL, frozenset(), frozenset(), False, False),
    "widescreen_scale_y_wrap": (1, CDECL, frozenset(), frozenset(), False, False),
    "any_aspect_frame_wrap": (0, CDECL, frozenset(), frozenset(), False, False),
    "any_aspect_frame_end_wrap": (0, CDECL, frozenset(), frozenset(), False, False),
    "hud_node_begin_wrap": (5, CDECL, frozenset(), frozenset(), False, False),
    "hud_node_end_wrap": (0, CDECL, frozenset(), frozenset(), False, False),
    "hud_start_lights_begin_wrap": (2, CDECL, frozenset(), frozenset(), False, False),
    "hud_start_lights_end_wrap": (0, CDECL, frozenset(), frozenset(), False, False),
    "pause_menu_begin_wrap": (0, CDECL, frozenset(), frozenset(), False, False),
    "pause_menu_end_wrap": (0, CDECL, frozenset(), frozenset(), False, False),
    "display_mode_set_wrap": (1, CDECL, frozenset(), frozenset(), False, False),
    "grAlphaBlendFunction": (4, STDCALL, frozenset(), frozenset(), False, False),
    "grAlphaCombine": (5, STDCALL, frozenset(), frozenset(), False, False),
    "grAlphaTestFunction": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grAlphaTestReferenceValue": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grBufferClear": (3, STDCALL, frozenset(), frozenset(), False, False),
    "grBufferSwap": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grChromakeyMode": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grChromakeyValue": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grClipWindow": (4, STDCALL, frozenset(), frozenset(), False, False),
    "grColorCombine": (5, STDCALL, frozenset(), frozenset(), False, False),
    "grCullMode": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grDepthBiasLevel": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grDepthBufferFunction": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grDepthBufferMode": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grDepthMask": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grDitherMode": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grDrawLine": (2, STDCALL, frozenset(), frozenset((0,1,)), False, False),
    "grDrawTriangle": (3, STDCALL, frozenset(), frozenset((0,1,2,)), False, False),
    "grFogColorValue": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grFogMode": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grFogTable": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "grGammaCorrectionValue": (1, STDCALL, frozenset((0,)), frozenset(), False, False),
    "grGlideInit": (0, STDCALL, frozenset(), frozenset(), False, False),
    "grGlideShutdown": (0, STDCALL, frozenset(), frozenset(), False, False),
    "grRenderBuffer": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grSstIdle": (0, STDCALL, frozenset(), frozenset(), False, False),
    "grSstIsBusy": (0, STDCALL, frozenset(), frozenset(), False, False),
    "grSstQueryHardware": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "grSstSelect": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grSstStatus": (0, STDCALL, frozenset(), frozenset(), False, False),
    "grSstWinClose": (0, STDCALL, frozenset(), frozenset(), False, False),
    "grSstWinOpen": (7, STDCALL, frozenset(), frozenset(), False, False),
    "grTexCalcMemRequired": (4, STDCALL, frozenset(), frozenset(), False, False),
    "grTexClampMode": (3, STDCALL, frozenset(), frozenset(), False, False),
    "grTexCombine": (7, STDCALL, frozenset(), frozenset(), False, False),
    "grTexCombineFunction": (2, STDCALL, frozenset(), frozenset(), False, False),
    "grTexDownloadMipMap": (4, STDCALL, frozenset(), frozenset((3,)), False, False),
    "grTexDownloadTable": (3, STDCALL, frozenset(), frozenset((2,)), False, False),
    "grTexFilterMode": (3, STDCALL, frozenset(), frozenset(), False, False),
    "grTexMaxAddress": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grTexMinAddress": (1, STDCALL, frozenset(), frozenset(), False, False),
    "grTexMipMapMode": (3, STDCALL, frozenset(), frozenset(), False, False),
    "grTexSource": (4, STDCALL, frozenset(), frozenset((3,)), False, False),
    "guFogGenerateExp": (2, STDCALL, frozenset((1,)), frozenset((0,)), False, False),
    "htons_wrap": (1, STDCALL, frozenset(), frozenset(), False, False),
    "iSNDdirectcaps_": (1, WATCOM_FASTCALL, frozenset(), frozenset((0,)), False, False),
    "iSNDdirectserve_": (1, CDECL, frozenset(), frozenset(), False, True),
    "iSNDdirectsetfunctions_wrap": (5, STDCALL, frozenset(), frozenset((0,1,2,4,)), False, False),
    "iSNDdirectstart_": (2, WATCOM_FASTCALL, frozenset(), frozenset((1,)), False, False),
    "iSNDdirectstop_": (0, STDCALL, frozenset(), frozenset(), False, False),
    "iSNDdllversion_": (0, STDCALL, frozenset(), frozenset(), False, False),
    "inet_addr_wrap": (1, STDCALL, frozenset(), frozenset((0,)), False, False),
    "inet_ntoa_wrap": (1, STDCALL, frozenset(), frozenset(), True, False),
    "ioctlsocket_wrap": (3, STDCALL, frozenset(), frozenset((2,)), False, False),
    "listen_wrap": (2, STDCALL, frozenset(), frozenset(), False, False),
    "malloc_wrap": (1, CDECL, frozenset(), frozenset(), True, False),
    "processAxes": (1, WATCOM_FASTCALL, frozenset(), frozenset(), False, False),
    "recv_wrap": (4, STDCALL, frozenset(), frozenset((1,)), False, False),
    "select_wrap": (5, STDCALL, frozenset(), frozenset((1,2,3,4,)), False, False),
    "send_wrap": (4, STDCALL, frozenset(), frozenset((1,)), False, False),
    "setsockopt_wrap": (5, STDCALL, frozenset(), frozenset((3,)), False, False),
    "socket_wrap": (3, STDCALL, frozenset(), frozenset(), False, False),
    "startTimer": (0, STDCALL, frozenset(), frozenset(), False, True),
    "stopTimer": (0, STDCALL, frozenset(), frozenset(), False, True),
    "timeBeginPeriod_wrap": (1, STDCALL, frozenset(), frozenset(), False, False),
    "timeEndPeriod_wrap": (1, STDCALL, frozenset(), frozenset(), False, False),
    "timeGetDevCaps_wrap": (2, STDCALL, frozenset(), frozenset((0,)), False, False),
    "time_wrap": (1, CDECL, frozenset(), frozenset((0,)), False, False),
}

SIZE_MAP = {
    "byte": 1,
    "word": 2,
    "dword": 4,
    "qword": 8,
}

REGS_MAP = {
    "eax": 4, "ecx": 4, "edx": 4, "ebx": 4,
    "esp": 4, "ebp": 4, "esi": 4, "edi": 4,
    "ax": 2, "cx": 2, "dx": 2, "bx": 2,
    "sp": 2, "bp": 2, "si": 2, "di": 2,
    "al": 1, "ah": 1, "cl": 1, "ch": 1,
    "dl": 1, "dh": 1, "bl": 1, "bh": 1,
    "cs": 2, "ds": 2, "es": 2, "fs": 2,
    "gs": 2, "ss": 2,
}

OPERAND_SIZES = {0: "", 1: "byte", 2: "word", 4: "dword", 8: "qword"}
REGISTERS = {
    "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi",
    "ax", "cx", "dx", "bx", "sp", "bp", "si", "di",
    "al", "ah", "cl", "ch", "dl", "dh", "bl", "bh",
    "cs", "ds", "es", "fs", "gs", "ss",
}
COND_JMP_TO_FN = {"ja", "jb", "jbe", "jg", "jge", "jl", "jle", "jnb", "jns", "jnz", "js", "jz"}
MNEMONIC_0_ARGS_TO_FN = {
    "cpuid", "leave", "pusha", "popa", "pushf", "popf",
    "movsb", "movsw", "movsd", "stosb", "stosd", "sahf", "lahf",
}
MNEMONIC_1_ARGS_TO_FN = {"inc", "dec", "neg", "setnbe"}
MNEMONIC_2_ARGS_TO_FN = {
    "add", "sub", "and", "or", "xor", "test", "adc", "sbb",
    "cmp", "sar", "shr", "shl", "bsr", "rol", "ror",
}
MNEMONIC_MMX = {
    "emms", "movd", "psllq", "por", "movq", "punpcklbw", "pmulhw",
    "punpckhwd", "punpcklwd", "paddsw", "punpckhbw", "psrlw",
    "packuswb", "pxor", "psrld", "pmaddwd", "psrlq", "paddw",
    "psrad", "packssdw", "packsswb", "paddd", "pslld",
}


class TranslationError(Exception):
    pass


def qt_simplified(s: str) -> str:
    """Equivalent of QByteArray/QString::simplified() for ASCII input."""
    return " ".join(s.split())


def bits_str_from_size(size: int, suffix: str = "i") -> str:
    if size == 1:
        return "8" + suffix
    if size == 2:
        return "16" + suffix
    if size == 4:
        return "32" + suffix
    if size == 8:
        return "64" + suffix
    raise TranslationError("Unknown size: " + str(size))


def qt_to_uint(s: str, base: int = 0):
    """Minimal QString/QByteArray::toUInt equivalent returning (ok, value)."""
    if not s:
        return False, 0
    i = 0
    n = len(s)
    while i < n and s[i] in " \t\r\n\v\f":
        i += 1
    if i < n and s[i] == "+":
        i += 1
    if base == 0:
        if i + 1 < n and s[i] == "0" and s[i + 1] in "xX":
            base = 16
            i += 2
        elif i < n and s[i] == "0":
            base = 8
        else:
            base = 10
    elif base == 16:
        if i + 1 < n and s[i] == "0" and s[i + 1] in "xX":
            i += 2
    elif base == 8:
        if i < n and s[i] == "0":
            i += 1
    if i >= n:
        return False, 0
    value = 0
    digits = 0
    while i < n:
        c = s[i]
        if "0" <= c <= "9":
            d = ord(c) - 48
        elif "a" <= c <= "z":
            d = ord(c) - 97 + 10
        elif "A" <= c <= "Z":
            d = ord(c) - 65 + 10
        else:
            break
        if d >= base:
            break
        value = value * base + d
        if value > 0xFFFFFFFF:
            return False, 0
        digits += 1
        i += 1
    if digits == 0 or i != n:
        return False, 0
    return True, value


class Operand:
    __slots__ = ("name", "size")

    def __init__(self, name: str = "", size: int = 0):
        self.name = name
        self.size = size

    def copy(self):
        return Operand(self.name, self.size)

    def get_bits_str_from_size(self) -> str:
        return bits_str_from_size(self.size, "")

    def get_name(self, is_float: bool = False) -> str:
        return self.name.replace("###", bits_str_from_size(self.size, "f" if is_float else "i"))

    def repair_name(self):
        self.name = self.name.replace("###", bits_str_from_size(self.size))


def repair_operands_sizes(operands, offset: int = 0):
    a = operands[offset]
    b = operands[offset + 1]
    if not a.size and not b.size:
        raise TranslationError("One of operands must have a size")
    if not a.size:
        a.size = b.size
    elif not b.size:
        b.size = a.size
    a.repair_name()
    b.repair_name()


class Instruction:
    __slots__ = ("label", "rep", "mnemonic", "operands")

    def __init__(self, line: str):
        self.label = ""
        self.rep = ""
        self.mnemonic = ""
        self.operands = []

        parts = [part.split(" ") for part in line.split(",")]
        if not parts:
            return
        if len(parts) == 1 and parts[0][0].endswith(":"):
            self.label = parts[0][0]
            return

        if parts[0][0].startswith("rep"):
            self.rep = parts[0].pop(0)
        if not parts[0]:
            raise TranslationError("Bad rep instruction")
        self.mnemonic = parts[0].pop(0)
        if self.rep:
            return

        for i, part in enumerate(parts):
            if not part:
                continue
            operand = Operand()
            size = SIZE_MAP.get(part[0])
            if size is not None:
                operand.size = size
                part.pop(0)
            if len(part) != 1:
                raise TranslationError("Bad part: " + str(i + 1))
            operand.name = part[0]
            reg_size = REGS_MAP.get(operand.name)
            if reg_size is None:
                # Convert trailing hex numbers ending with 'h'.
                name = operand.name
                h_idx = name.find("h")
                n = 0
                while h_idx > 0:
                    d = name[h_idx - 1].lower()
                    if ("0" <= d <= "9") or ("a" <= d <= "f"):
                        n += 1
                        h_idx -= 1
                        continue
                    break
                if n and ("0" <= name[h_idx] <= "9"):
                    ok = h_idx == 0
                    if not ok:
                        c = name[h_idx - 1]
                        ok = c in "[(+-*/"
                    if ok:
                        number = name[h_idx:h_idx + n]
                        if number.startswith("0"):
                            number = number[1:]
                        operand.name = name.replace(name[h_idx:h_idx + n + 1], "0x" + number)

                # Convert [address] operands.
                name = operand.name
                if name.endswith("]"):
                    idx = name.find("[")
                    if idx > -1:
                        ok = True
                        remove_brackets = True
                        val_str = ""
                        if idx > 0:
                            val_str = name[:idx]
                            ok, val = qt_to_uint(val_str, 16 if val_str.startswith("0x") else 10)
                            if ok:
                                val_str = ("0x%x" % val) if val >= 10 else str(val)
                            elif operand.size == 0:
                                remove_brackets = False
                            else:
                                if val_str.startswith("(") and val_str.endswith(")"):
                                    val_str = val_str[1:-1]
                        if remove_brackets:
                            inner = name[idx + 1:]
                            if inner.endswith("]"):
                                inner = inner[:-1]
                            if val_str:
                                if ok:
                                    inner = inner + "+" + val_str
                                else:
                                    inner = val_str + "+" + inner
                            operand.name = "to###(" + inner + ")"
            else:
                if not operand.size:
                    operand.size = reg_size
                elif operand.size != reg_size:
                    raise TranslationError("Detected size differs")
            self.operands.append(operand)


class AsmFile:
    __slots__ = ("lines", "subroutines", "jumptables")

    def __init__(self):
        self.lines = []
        self.subroutines = []
        self.jumptables = []


def read_assembly_file(file_name: str) -> AsmFile:
    asm = AsmFile()
    raw_lines = Path(file_name).read_text(encoding="latin-1").split("\n")
    remaining = []

    idx = 0
    n = len(raw_lines)
    while idx < n:
        s = raw_lines[idx]
        if not s.startswith(";") and s.endswith(";SUBROUTINE"):
            colon = s.find(":")
            if colon > -1:
                label = s[:colon]
                j = idx + 1
                while j < n:
                    e = raw_lines[j]
                    if e.startswith(";") and " endp" in e:
                        break
                    j += 1
                if j >= n:
                    raise TranslationError('Variable "labelAndLineNumber" is empty')
                end_line = raw_lines[j]
                if label not in end_line:
                    raise TranslationError("Bad endp name for " + label)
                body = []
                for k in range(idx + 1, j):
                    line = raw_lines[k]
                    semi = line.find(";")
                    if semi > -1:
                        line = line[:semi]
                    line = qt_simplified(line)
                    line = line.replace(", ", ",")
                    if not line or line == "nop" or line == "wait":
                        continue
                    body.append(line)
                if body:
                    last = body[-1]
                    if (not last.startswith("jmp ") and not last.startswith("ret")
                            and last != "call ExitProcess_wrap" and not last.startswith("%")):
                        sys.stderr.write("Incorrect subroutine ending: " + label + "\n")
                asm.subroutines.append((label, body))
                idx = j + 1
                # Continue with the line after the endp marker.
                continue
        remaining.append(s)
        idx += 1

    # Extract jump tables and strip their `off_...:` labels / comments.
    pending_label = ""
    pending_idx = -1
    i = 0
    while i < len(remaining):
        s = remaining[i]
        semi = s.find(";")
        if semi > -1:
            s = s[:semi]
        s = qt_simplified(s)
        colon = s.find(":")
        if colon > -1:
            if pending_idx > -1:
                jumptable = "static const void *const " + pending_label + "[] = {\n\t"
                j = pending_idx
                k = j
                while j < i:
                    line = qt_simplified(remaining[k])
                    del remaining[k]
                    if not line.startswith(";") and line:
                        line = line[3:]
                        if line.startswith("loc_"):
                            line = "&&" + line
                        elif line == "0":
                            line = "nullptr"
                        jumptable += "\t" + line + ",\n\t"
                    j += 1
                asm.jumptables.append((jumptable + "};", ""))
                i = pending_idx
            if s.startswith("off_") and "dd loc_" in s:
                pending_label = s[:colon]
                pending_idx = i
                s = s[colon + 2:]
                remaining[i] = s
            else:
                pending_label = ""
                pending_idx = -1
        elif pending_idx > -1:
            remaining[i] = s
        i += 1

    for label, code in asm.subroutines:
        for line in code:
            colon = line.find(":")
            if colon > -1:
                loc = line[:colon]
                for t_idx, (table, owner) in enumerate(asm.jumptables):
                    if not owner and loc in table:
                        asm.jumptables[t_idx] = (table, label)
                        break

    asm.lines = remaining
    return asm


def get_variables(asm: AsmFile) -> str:
    lines = asm.lines
    n = len(lines)

    def interpret_times(line: str):
        mul = 1
        if line.startswith("times "):
            line = line[6:]
            pos = line.find(" ")
            if pos < 0:
                raise TranslationError('"times" value error')
            val = line[:pos]
            base = 10
            if val.endswith("h"):
                val = val[:-1]
                base = 16
            ok, mul = qt_to_uint(val, base)
            if not ok:
                raise TranslationError('"times" value error')
            line = line[pos + 1:]
        return mul, line

    bss_labels = set()
    data_labels = set()
    sub_labels = {label for label, _ in asm.subroutines}

    in_bss = False
    in_data = False
    for raw in lines:
        line = qt_simplified(raw)
        if line.startswith("section .bss"):
            in_bss = True
            in_data = False
            continue
        if line.startswith("section .text"):
            in_bss = False
            in_data = True
            continue
        if not line or line.startswith(";"):
            continue
        colon = line.find(":")
        if colon > 0:
            if in_bss:
                bss_labels.add(line[:colon])
            elif in_data:
                data_labels.add(line[:colon])

    out = ["struct packed {\n\tint8_t\n\t"]
    # BSS labels.
    bss_defines = []
    bss_bytes = 0
    bss_all_bytes = 0
    bss_label = ""

    def add_bss_cvar():
        nonlocal bss_bytes, bss_all_bytes, bss_label
        if bss_label:
            modulo4 = bss_all_bytes % 4
            if modulo4 != 0 and (
                bss_label.startswith("flt_") or bss_label.startswith("dbl_")
                or bss_label == "dword_5A179C"
            ):
                bytes_align = 4 - modulo4
                out.append(bss_label + "_align[" + str(bytes_align) + "],\n\t")
                bss_all_bytes += bytes_align
            out.append(bss_label + "[" + str(bss_bytes) + "],\n\t")
            bss_defines.append(
                "#if NFS_GUEST64\n#define " + bss_label
                + " ((uint32_t)(Guest::BssBase + offsetof(decltype(_bssInit), "
                + bss_label + ")))\n#else\n#define " + bss_label
                + " ((uint32_t)(uintptr_t)&_bssInit." + bss_label + ")\n#endif\n"
            )
            bss_all_bytes += bss_bytes

    try:
        bss_start = lines.index("section .bss") + 1
    except ValueError:
        bss_start = n
    for i in range(bss_start, n):
        line = qt_simplified(lines[i])
        if not line:
            continue
        colon = line.find(":")
        if colon > -1:
            add_bss_cvar()
            bss_bytes = 0
            bss_label = line[:colon]
            line = line[colon + 2:]
        mul, line = interpret_times(line)
        if len(line) > 1:
            c = line[1]
            if c == "b":
                bss_bytes += mul
            elif c == "w":
                bss_bytes += mul * 2
            elif c == "d":
                bss_bytes += mul * 4
            elif c == "q":
                bss_bytes += mul * 8
    add_bss_cvar()
    out_text = "".join(out)
    out_text = out_text[:-3]
    out_text += ";\n\n" + "".join(bss_defines) + "\n} static _bssInit alignas(4);\n\n"

    # Data labels.
    out = [out_text, "struct packed {\n"]
    data_defines = []
    initialization = ""
    data_all_bytes = 0

    def maybe_convert_hex(v: str) -> str:
        if v.endswith("h"):
            v = v[:-1]
            if v.startswith("0") and len(v) > 1:
                v = v[1:]
        return v

    values = []
    data_label = ""

    def add_data_cvar():
        nonlocal values, data_label, data_all_bytes, initialization
        if not values:
            return
        has_pointers = any(t == "p" for _, t in values)
        if has_pointers:
            for vi in range(len(values)):
                v, t = values[vi]
                if t == "p":
                    plus_idx = v.find("+")
                    if plus_idx > -1:
                        if v.endswith("h"):
                            v = v[:-1]
                            plus_idx += 1
                            if plus_idx < len(v) and v[plus_idx] == "0":
                                v = v[:plus_idx + 1] + "x" + v[plus_idx + 1:]
                            else:
                                v = v[:plus_idx] + "0x" + v[plus_idx:]
                    id_ = v
                    suffix = ""
                    plus = id_.find("+")
                    if plus > -1:
                        suffix = id_[plus:]
                        id_ = id_[:plus]
                    if id_.startswith("(") and id_.endswith(")"):
                        id_ = id_[1:-1]
                    if id_ in bss_labels or id_ in data_labels:
                        v = id_ + suffix
                    elif id_ in sub_labels:
                        v = "FH_" + id_ + suffix
                    else:
                        ok, _ = qt_to_uint(id_, 0)
                        if not ok:
                            raise TranslationError(
                                "Unknown pointer label in " + data_label + ": " + v
                            )
                        v = "(uint32_t)(uintptr_t)(" + v + ")"
                    values[vi] = (v, t)
                elif t == "4" and v == "0x0":
                    values[vi] = ("0", "p")

        modulo4 = data_all_bytes % 4
        if modulo4 != 0 and (
            data_label.startswith("flt_") or data_label.startswith("dbl_")
        ):
            bytes_align = 4 - modulo4
            out.append(
                "\tstruct packed {int8_t " + data_label + "_align["
                + str(bytes_align) + "];};\n"
            )
            initialization += "\t{}, /* align */\n"
            data_all_bytes += bytes_align

        out.append("\tstruct packed {")
        var_num = 0
        arr_len = 0
        last_type = "\0"

        def flush_field():
            nonlocal last_type, arr_len, data_all_bytes, var_num
            if last_type == "\0":
                return
            if last_type == "1":
                out.append("int8_t ")
                data_all_bytes += arr_len
            elif last_type == "2":
                out.append("int16_t ")
                data_all_bytes += arr_len * 2
            elif last_type == "4":
                out.append("int32_t ")
                data_all_bytes += arr_len * 4
            elif last_type == "f":
                out.append("float ")
                data_all_bytes += arr_len * 4
            elif last_type == "d":
                out.append("double ")
                data_all_bytes += arr_len * 8
            elif last_type == "p":
                out.append("uint32_t ")
                data_all_bytes += arr_len * 4
            elif last_type in ("s", "S"):
                out.append("char ")
                data_all_bytes += arr_len
            else:
                raise TranslationError("Unsupported type: " + last_type)
            suffix = ("[" + str(arr_len) + "];") if (
                arr_len > 1 or last_type in ("s", "S")
            ) else ";"
            out.append("x" + format(var_num, "02X") + suffix)
            var_num += 1

        for v, t in values:
            if t == last_type:
                arr_len += 1
            else:
                flush_field()
                last_type = t
                if last_type in ("s", "S"):
                    arr_len = len(v) - 2 + (1 if last_type == "s" else 0)
                    pos = 0
                    while True:
                        pos = v.find("\\\\", pos)
                        if pos < 0:
                            break
                        arr_len -= 1
                        pos += 2
                    flush_field()
                    last_type = "\0"
                arr_len = 1
        flush_field()

        data_defines.append(
            "#if NFS_GUEST64\n#define " + data_label
            + " ((uint32_t)(Guest::DataBase + offsetof(decltype(_dataInit), "
            + data_label + ")))\n#else\n#define " + data_label
            + " ((uint32_t)(uintptr_t)&_dataInit." + data_label + ")\n#endif\n"
        )
        out.append("} " + data_label + ";\n")

        initialization += "\t{"
        for v, t in values:
            if t == "S":
                lit = v[1:-1]
                initialization += "{"
                pos = 0
                llen = len(lit)
                while pos < llen:
                    ch = lit[pos]
                    if ch == "\\" and pos + 1 < llen:
                        pos += 1
                        ch = lit[pos]
                    if ch == "'":
                        ch = "\\'"
                    initialization += "'" + ch + "',"
                    pos += 1
                initialization = initialization[:-1]
                initialization += "},"
            elif t in ("1", "2", "4"):
                ctype = {"1": "int8_t", "2": "int16_t", "4": "int32_t"}[t]
                initialization += "static_cast<" + ctype + ">(" + v + "),"
            else:
                initialization += v + ","
        initialization = initialization[:-1]
        initialization += "}, /* " + data_label + " */\n"
        values = []

    try:
        text_start = lines.index("section .text") + 1
        bss_end = lines.index("section .bss")
    except ValueError:
        text_start = n
        bss_end = n
    for i in range(text_start, bss_end):
        line = lines[i]
        if line.startswith(";"):
            continue
        semicolon = line.find(";")
        quote = line.find("'")
        if quote < 0 or (semicolon > -1 and quote > semicolon):
            if semicolon > -1:
                line = line[:semicolon]
                while line.endswith(" "):
                    line = line[:-1]
        if not line:
            continue
        if line.startswith("\t"):
            line = line[1:]
        if line.startswith("section "):
            continue
        colon = line.find(":")
        quote = line.find("'")
        if colon > -1 and (quote < 0 or quote > colon):
            add_data_cvar()
            data_label = line[:colon]
            line = line[colon + 2:]
        mul, line = interpret_times(line)
        if len(line) < 2:
            raise TranslationError("Bad data line")
        s = line[1]
        line = line[3:]
        vals = []
        if s != "b" or "'" not in line:
            vals = line.replace(" ", "").split(",")
            if mul > 1 and len(vals) > 1:
                raise TranslationError('Bad "times" usage')
        if s == "b":
            if vals:
                for v in vals:
                    v = maybe_convert_hex(v)
                    for _ in range(mul):
                        values.append(("0x" + v, "1"))
            else:
                if mul > 1:
                    raise TranslationError('String mustn\'t use "times"')
                if line.count("'") % 2:
                    raise TranslationError("Bad string")
                line = line.replace("\\", "\\\\")
                st = ['"']
                val = []
                has_terminator = False

                def flush_val():
                    nonlocal has_terminator
                    if not val:
                        return
                    vv = maybe_convert_hex("".join(val))
                    val.clear()
                    if vv == "0":
                        has_terminator = True
                    else:
                        lv = vv.lower()
                        if lv == "a":
                            st.append("\\n")
                        elif lv == "d":
                            st.append("\\r")
                        elif lv == "27":
                            st.append("'")
                        else:
                            raise TranslationError("Unsupported string data: " + vv)

                str_is_open = False
                for c in line:
                    if c == "'":
                        str_is_open = not str_is_open
                        continue
                    if str_is_open:
                        st.append(c)
                    else:
                        if c == ",":
                            flush_val()
                            continue
                        val.append(c)
                flush_val()
                st.append('"')
                str_value = "".join(st)
                values.append((str_value, "s" if has_terminator else "S"))
        elif s == "w":
            for v in vals:
                v = maybe_convert_hex(v)
                for _ in range(mul):
                    values.append(("0x" + v, "2"))
        elif s == "d":
            for v in vals:
                if "." in v:
                    for _ in range(mul):
                        values.append((v + "f", "f"))
                else:
                    first = v[0] if v else "\0"
                    if not ("0" <= first <= "9"):
                        for _ in range(mul):
                            values.append((v, "p"))
                    else:
                        v = maybe_convert_hex(v)
                        for _ in range(mul):
                            values.append(("0x" + v, "4"))
        elif s == "q":
            for v in vals:
                for _ in range(mul):
                    values.append((v, "d"))

    add_data_cvar()
    result = "".join(out)
    result += (
        "\n" + "".join(data_defines) + "\n} static _dataInit alignas(4) = {\n"
        + initialization + "};\n"
    )
    result += (
        "\n#if NFS_GUEST64\n"
        "static_assert(Guest::DataBase + sizeof(_dataInit) <= Guest::BssBase, \"guest data overlaps bss\");\n"
        "static_assert(Guest::BssBase + sizeof(_bssInit) <= Guest::StackBase, \"guest bss overlaps stacks\");\n"
        "#define _data (*(decltype(_dataInit) *)(Guest::arena + Guest::DataBase))\n"
        "#define _bss (*(decltype(_bssInit) *)(Guest::arena + Guest::BssBase))\n"
        "#else\n"
        "#define _data _dataInit\n"
        "#define _bss _bssInit\n"
        "#endif\n"
    )
    return result


X87_COND_JUMPS = {
    "ja", "jb", "jbe", "jg", "jge", "jl", "jle", "jnb", "jns", "jnz",
    "js", "jz", "jecxz",
}

X87_LOCAL_MNEMONICS = {
    "fld", "fild", "fldz", "fld1", "fchs", "fsqrt", "fcos", "fptan",
    "fst", "fstp", "fistp", "fcomp", "fcompp", "fxch", "frndint",
    "fadd", "fsub", "fsubr", "fmul", "fdiv", "fdivr",
    "faddp", "fsubp", "fsubrp", "fmulp", "fdivp", "fdivrp",
}


def x87_stack_delta(instr: Instruction):
    mnemonic = instr.mnemonic
    if mnemonic in ("fld", "fild", "fldz", "fld1", "fptan"):
        return 1
    if mnemonic in ("fchs", "fsqrt", "fcos", "fxch",
                    "fadd", "fsub", "fsubr", "fmul", "fdiv", "fdivr",
                    "fst", "fstcw", "fldcw", "fnstsw", "frndint"):
        return 0
    if mnemonic in ("fstp", "fistp", "fcomp"):
        return -1
    if mnemonic in ("faddp", "fsubp", "fsubrp", "fmulp", "fdivp", "fdivrp"):
        return -1
    if mnemonic == "fcompp":
        return -2
    return None


def x87_min_depth(instr: Instruction):
    mnemonic = instr.mnemonic
    operands = instr.operands

    def st_index(operand):
        return int(operand.name[2:])

    if mnemonic == "fld" and operands[0].name.startswith("st"):
        return st_index(operands[0]) + 1
    if mnemonic == "fcomp" and operands and operands[0].name.startswith("st"):
        return max(1, st_index(operands[0]) + 1)
    if mnemonic in ("fchs", "fsqrt", "fcos", "fptan", "fcomp", "frndint",
                    "fst", "fstp", "fistp", "fxch"):
        if mnemonic in ("fst", "fstp", "fxch") and operands[0].name.startswith("st"):
            return max(1, st_index(operands[0]) + 1)
        return 1
    if mnemonic in ("fadd", "fsub", "fsubr", "fmul", "fdiv", "fdivr"):
        if len(operands) == 2:
            return max(st_index(operands[0]), st_index(operands[1])) + 1
        return 1
    if mnemonic in ("faddp", "fsubp", "fsubrp", "fmulp", "fdivp", "fdivrp"):
        return max(st_index(operands[0]), st_index(operands[1])) + 1
    if mnemonic == "fcompp":
        return 2
    return 0


def analyze_x87_function(code):
    """Return per-line x87 stack depths when the function can use locals safely.

    The function must balance the x87 stack at every branch merge, call and
    return, and contain only x87 operations that the local-stack emitter
    implements. Returning None keeps the original FPU-object emission.
    """
    instructions = []
    has_local = False
    for line in code:
        if line.startswith("%"):
            instructions.append(None)
            continue
        instr = Instruction(line)
        instructions.append(instr)
        if not instr.label and instr.mnemonic in X87_LOCAL_MNEMONICS:
            has_local = True
    if not has_local:
        return None

    labels = {}
    for i, instr in enumerate(instructions):
        if instr is not None and instr.label:
            labels[instr.label[:-1]] = i

    depths = {0: 0}
    work = [0]
    while work:
        i = work.pop()
        if i >= len(instructions):
            continue
        instr = instructions[i]
        depth = depths[i]
        next_depth = depth
        successors = []
        if instr is None or instr.label:
            successors = [i + 1]
        else:
            mnemonic = instr.mnemonic
            if mnemonic in ("ret", "retn"):
                if depth != 0:
                    return None
            elif mnemonic == "call":
                operand = instr.operands[0].name if instr.operands else ""
                if depth != 0 and operand != "__CHP":
                    return None
                successors = [i + 1]
            elif mnemonic == "jmp":
                if len(instr.operands) != 1:
                    return None
                name = instr.operands[0].name
                if name not in labels:
                    return None
                successors = [labels[name]]
            elif mnemonic in X87_COND_JUMPS:
                if len(instr.operands) != 1:
                    return None
                name = instr.operands[0].name
                if name not in labels:
                    return None
                successors = [labels[name], i + 1]
            elif mnemonic.startswith("f"):
                delta = x87_stack_delta(instr)
                if delta is None:
                    return None
                if depth < x87_min_depth(instr):
                    return None
                next_depth = depth + delta
                successors = [i + 1]
            else:
                successors = [i + 1]

        if next_depth < 0 or next_depth > 8:
            return None
        for target in successors:
            if target >= len(instructions):
                continue
            if target in depths:
                if depths[target] != next_depth:
                    return None
            else:
                depths[target] = next_depth
                work.append(target)

    if len(depths) != len(instructions):
        return None
    return depths


def x87_chop_elision_safe(code, x87_depths):
    """Return True when every __CHP result is consumed only by fistp.

    Local-x87 functions emit fistp through fistpValue(), which truncates its
    input, so __CHP can be skipped there.  Fall back to explicit truncation if
    a value reaches any other floating-point use or control flow merge.
    """
    instructions = []
    for line in code:
        if line.startswith("%"):
            instructions.append(None)
        else:
            instructions.append(Instruction(line))
    labels = {}
    for i, instr in enumerate(instructions):
        if instr is not None and instr.label:
            labels[instr.label[:-1]] = i

    def slot_mask(depth, logical):
        return 1 << ((logical - depth) & 7)

    states = {0: 0}
    work = [0]
    while work:
        i = work.pop()
        if i >= len(instructions):
            continue
        instr = instructions[i]
        depth = x87_depths[i]
        mask = states[i]
        next_mask = mask
        successors = []
        if instr is None or instr.label:
            successors = [i + 1]
        else:
            mnemonic = instr.mnemonic
            operands = instr.operands
            top = slot_mask(depth, 0)
            if mnemonic in ("ret", "retn"):
                if mask != 0:
                    return False
            elif mnemonic == "call":
                operand = operands[0].name if operands else ""
                if operand == "__CHP":
                    if depth < 1:
                        return False
                    next_mask |= top
                elif mask != 0:
                    return False
                successors = [i + 1]
            elif mnemonic == "jmp":
                if len(operands) != 1 or operands[0].name not in labels:
                    return False
                successors = [labels[operands[0].name]]
            elif mnemonic in X87_COND_JUMPS:
                if len(operands) != 1 or operands[0].name not in labels:
                    return False
                successors = [labels[operands[0].name], i + 1]
            elif mnemonic in ("fld", "fild", "fldz", "fld1"):
                pushed = slot_mask(depth + 1, 0)
                next_mask &= ~pushed
                if mnemonic == "fld" and operands[0].name.startswith("st"):
                    source = int(operands[0].name[2:])
                    if mask & slot_mask(depth, source):
                        next_mask |= pushed
                successors = [i + 1]
            elif mnemonic == "fxch":
                other = int(operands[0].name[2:])
                other_mask = slot_mask(depth, other)
                if bool(mask & top) != bool(mask & other_mask):
                    next_mask = mask ^ (top | other_mask)
                successors = [i + 1]
            elif mnemonic in ("fstcw", "fldcw", "fnstsw"):
                successors = [i + 1]
            elif mnemonic in ("fchs", "fsqrt", "fcos", "frndint"):
                if mask & top:
                    return False
                successors = [i + 1]
            elif mnemonic == "fptan":
                if mask & top:
                    return False
                next_mask &= ~slot_mask(depth + 1, 0)
                successors = [i + 1]
            elif mnemonic in ("fadd", "fsub", "fsubr", "fmul", "fdiv", "fdivr"):
                used = top
                if len(operands) == 2:
                    used |= slot_mask(depth, int(operands[0].name[2:]))
                    used |= slot_mask(depth, int(operands[1].name[2:]))
                if mask & used:
                    return False
                successors = [i + 1]
            elif mnemonic in ("faddp", "fsubp", "fsubrp", "fmulp", "fdivp", "fdivrp"):
                used = slot_mask(depth, int(operands[0].name[2:]))
                if len(operands) == 2:
                    used |= slot_mask(depth, int(operands[1].name[2:]))
                if mask & used:
                    return False
                next_mask &= ~(top | used)
                successors = [i + 1]
            elif mnemonic == "fst":
                if operands[0].name.startswith("st"):
                    dest = slot_mask(depth, int(operands[0].name[2:]))
                    if mask & top:
                        next_mask |= dest
                    else:
                        next_mask &= ~dest
                elif mask & top:
                    return False
                successors = [i + 1]
            elif mnemonic == "fstp":
                if operands[0].name.startswith("st"):
                    dest_index = int(operands[0].name[2:])
                    if dest_index == 0:
                        next_mask &= ~top
                    else:
                        dest = slot_mask(depth, dest_index)
                        if mask & top:
                            next_mask |= dest
                        else:
                            next_mask &= ~dest
                        next_mask &= ~top
                else:
                    if mask & top:
                        return False
                    next_mask &= ~top
                successors = [i + 1]
            elif mnemonic == "fistp":
                next_mask &= ~top
                successors = [i + 1]
            elif mnemonic == "fcomp":
                used = top
                if operands and operands[0].name.startswith("st"):
                    used |= slot_mask(depth, int(operands[0].name[2:]))
                if mask & used:
                    return False
                next_mask &= ~top
                successors = [i + 1]
            elif mnemonic == "fcompp":
                used = top | slot_mask(depth, 1)
                if mask & used:
                    return False
                next_mask &= ~used
                successors = [i + 1]
            elif mnemonic.startswith("f"):
                return False
            else:
                successors = [i + 1]
        if next_mask < 0 or next_mask > 0xFF:
            return False
        for target in successors:
            if target >= len(instructions):
                continue
            old = states.get(target)
            if old is None:
                states[target] = next_mask
                work.append(target)
            elif old != (old | next_mask):
                states[target] = old | next_mask
                work.append(target)
    return len(states) == len(instructions)


X87_ROUNDING_MNEMONICS = {
    "fsqrt", "fcos", "fptan",
    "fadd", "fsub", "fsubr", "fmul", "fdiv", "fdivr",
    "faddp", "fsubp", "fsubrp", "fmulp", "fdivp", "fdivrp",
}

# Native wrappers that may synchronously call back into guest code.
X87_REENTRANT_EXTERNS = {
    "DispatchMessageA_wrap",
    "iSNDdirectserve_",
}


def find_constant_precision_functions(subroutines, x87_depths, ext_names):
    """Find local-x87 functions whose precision mode cannot change mid-body.

    A lifted function may hoist the 80-bit control-word precision check if no
    reachable direct, indirect or reentrant-wrapper call can execute
    fldcw/finit. __CHP saves and restores the control word around frndint, so
    it does not change precision.
    """
    sub_names = {label for label, _ in subroutines}
    calls = {}
    unsafe = set()
    has_round = set()
    for label, code in subroutines:
        direct = set()
        changes_cw = False
        indirect = False
        round_op = False
        for line in code:
            if line.startswith("%"):
                continue
            instr = Instruction(line)
            if instr.label:
                continue
            mnemonic = instr.mnemonic
            if mnemonic in ("finit", "fldcw"):
                changes_cw = True
            elif mnemonic == "call":
                target = instr.operands[0].name if instr.operands else ""
                if target == "__CHP":
                    pass
                elif target in sub_names:
                    direct.add(target)
                elif target in ext_names and target not in X87_REENTRANT_EXTERNS:
                    pass
                else:
                    indirect = True
            elif mnemonic in X87_ROUNDING_MNEMONICS:
                round_op = True
        calls[label] = direct
        if changes_cw and label != "__CHP":
            unsafe.add(label)
        if indirect:
            unsafe.add(label)
        if round_op:
            has_round.add(label)

    changed = True
    while changed:
        changed = False
        for label, direct in calls.items():
            if label in unsafe or label == "__CHP":
                continue
            if any(target in unsafe for target in direct):
                unsafe.add(label)
                changed = True

    return {
        label for label, depths in x87_depths.items()
        if depths is not None and label in has_round and label not in unsafe
    }


def emit_x87_local(instr: Instruction, depth: int, hoisted_precision: bool = False):
    mnemonic = instr.mnemonic
    operands = instr.operands

    def round_expr(expr: str) -> str:
        if hoisted_precision:
            return "fpu.roundPrecision(" + expr + ", singlePrecision)"
        return "fpu.roundPrecision(" + expr + ")"

    def slot(index: int) -> str:
        return "x87[" + str((index - depth) & 7) + "]"

    def pushed_slot() -> str:
        return "x87[" + str((-(depth + 1)) & 7) + "]"

    if mnemonic == "fld":
        if operands[0].name.startswith("st"):
            return pushed_slot() + " = " + slot(int(operands[0].name[2:]))
        return pushed_slot() + " = guestValue(" + operands[0].get_name(True) + ")"
    if mnemonic == "fild":
        return pushed_slot() + " = x87Fild(" + operands[0].get_name(False) + ")"
    if mnemonic == "fldz":
        return pushed_slot() + " = 0.0"
    if mnemonic == "fld1":
        return pushed_slot() + " = 1.0"
    if mnemonic == "fchs":
        return slot(0) + " = -" + slot(0)
    if mnemonic == "fsqrt":
        return slot(0) + " = " + round_expr("sqrt(" + slot(0) + ")")
    if mnemonic == "fcos":
        return slot(0) + " = " + round_expr("cos(" + slot(0) + ")")
    if mnemonic == "fptan":
        return (slot(0) + " = " + round_expr("tan(" + slot(0) + ")") + "; "
                + pushed_slot() + " = 1.0")
    if mnemonic == "frndint":
        return slot(0) + " = fpu.frndintValue(" + slot(0) + ")"
    if mnemonic == "fxch":
        return "std::swap(" + slot(0) + ", " + slot(int(operands[0].name[2:])) + ")"

    if mnemonic in ("fadd", "fsub", "fsubr", "fmul", "fdiv", "fdivr"):
        symbol = {"fadd": "+", "fsub": "-", "fsubr": "-", "fmul": "*", "fdiv": "/", "fdivr": "/"}[mnemonic]
        if len(operands) == 2:
            dest = slot(int(operands[0].name[2:]))
            source = slot(int(operands[1].name[2:]))
            if mnemonic in ("fsubr", "fdivr"):
                expr = source + " " + symbol + " " + dest
            else:
                expr = dest + " " + symbol + " " + source
        else:
            dest = slot(0)
            source = "guestValue(" + operands[0].get_name(True) + ")"
            if mnemonic == "fsubr":
                expr = source + " - " + dest
            elif mnemonic == "fdivr":
                expr = source + " / " + dest
            else:
                expr = dest + " " + symbol + " " + source
        return dest + " = " + round_expr(expr)

    if mnemonic in ("faddp", "fsubp", "fsubrp", "fmulp", "fdivp", "fdivrp"):
        base = mnemonic[:-1]
        symbol = {"fadd": "+", "fsub": "-", "fsubr": "-", "fmul": "*", "fdiv": "/", "fdivr": "/"}[base]
        dest = slot(int(operands[0].name[2:]))
        source = slot(int(operands[1].name[2:]))
        if base in ("fsubr", "fdivr"):
            expr = source + " " + symbol + " " + dest
        else:
            expr = dest + " " + symbol + " " + source
        return dest + " = " + round_expr(expr)

    if mnemonic in ("fst", "fstp"):
        if operands[0].name.startswith("st"):
            return slot(int(operands[0].name[2:])) + " = " + slot(0)
        return "fpu.storeValue(" + operands[0].get_name(True) + ", " + slot(0) + ")"
    if mnemonic == "fistp":
        return "fistpValue(" + operands[0].get_name(False) + ", " + slot(0) + ")"
    if mnemonic == "fcomp":
        if operands[0].name.startswith("st"):
            return "fpu.compare(" + slot(0) + ", " + slot(int(operands[0].name[2:])) + ")"
        return "fpu.compare(" + slot(0) + ", guestValue(" + operands[0].get_name(True) + "))"
    if mnemonic == "fcompp":
        return "fpu.compare(" + slot(0) + ", " + slot(1) + ")"
    raise TranslationError("Unsupported local x87 instruction: " + mnemonic)


COM_CALL_PATTERN_PREFIX = ("eax", "ecx", "edx", "ebx", "esi", "edi", "ebp")


def is_com_call_operand(operand: str) -> bool:
    if not operand.startswith("to###("):
        return False
    if not operand.endswith(")"):
        return False
    inner = operand[6:-1]
    for reg in COM_CALL_PATTERN_PREFIX:
        if inner == reg:
            return True
        if inner.startswith(reg + "+"):
            rest = inner[len(reg) + 1:]
            if rest.startswith("0x"):
                h = rest[2:]
                if h and all(("0" <= c <= "9") or ("A" <= c <= "F") or ("a" <= c <= "f") for c in h):
                    return True
            elif rest.isdigit():
                return True
    return False


def translate(asm_path: Path, output_path: Path, template_dir: Path) -> None:
    ext = EXTERNS
    asm = read_assembly_file(str(asm_path))
    subroutines = asm.subroutines
    jumptables = asm.jumptables
    sub_names = {label for label, _ in subroutines}

    for label, methods in COM_METHODS.items():
        if label not in sub_names:
            raise TranslationError("COM method thunk missing: " + label)
        for method in methods:
            if method not in COM_WRAPPERS:
                raise TranslationError("Unknown COM method in " + label + ": " + method)
        code = next(code for name, code in subroutines if name == label)
        count = 0
        for line in code:
            if line.startswith("%"):
                continue
            instr = Instruction(line)
            if (not instr.label and instr.mnemonic == "call" and len(instr.operands) == 1
                    and is_com_call_operand(instr.operands[0].name)):
                count += 1
        if count != len(methods):
            raise TranslationError(
                "COM call count mismatch in " + label + ": expected "
                + str(len(methods)) + ", found " + str(count)
            )

    small_subs = {label for label, code in subroutines if len(code) <= 8}

    code1 = (template_dir / "code1.cpp").read_text(encoding="latin-1")
    code2 = (template_dir / "code2.cpp").read_text(encoding="latin-1")
    out = [code1, "\n"]

    out.append("struct Game : public Application\n{\n")
    for label, _ in subroutines:
        out.append("\t" + ("FnSmall" if label in small_subs else "Fn") + "(void) _" + label + "();\n")
    out.append("};\n")

    # DirectInput COM thunks.
    def com_arg_expr(arg_type: str, index: int, guest64: bool) -> str:
        raw = "game.to32i(game.esp + " + str(index * 4) + ")"
        if arg_type == "I":
            return raw
        if guest64:
            if arg_type == "F":
                return "(void *)Guest::funcPtr((uint32_t)" + raw + ")"
            return "(void *)Guest::ptrOf((uint32_t)" + raw + ")"
        return "(void *)(uintptr_t)" + raw

    for name in COM_WRAPPERS:
        types = COM_ARG_TYPES.get(name, "")
        params = "void *arg0"
        for i, ch in enumerate(types):
            params += ", " + ("int32_t" if ch == "I" else "void *") + " arg" + str(i + 1)
        out.append('extern "C" int32_t ' + name + "(" + params + ");\n")
        out.append('extern "C" void ' + name + "_wrap(Game &game)\n{\n")

        def make_args(guest64: bool) -> str:
            args = []
            if guest64:
                args.append("(void *)Guest::ptrOf((uint32_t)game.to32i(game.esp + 4))")
            else:
                args.append("(void *)(uintptr_t)game.to32i(game.esp + 4)")
            for i, ch in enumerate(types):
                args.append(com_arg_expr(ch, i + 2, guest64))
            return ", ".join(args)

        out.append("#if NFS_GUEST64\n\tgame.eax = " + name + "(" + make_args(True) + ");\n")
        out.append("#else\n\tgame.eax = " + name + "(" + make_args(False) + ");\n#endif\n")
        out.append("\tgame.esp += " + str((len(types) + 1) * 4) + ";\n}\n")

    for label, _ in subroutines:
        out.append("static Fn(void) " + label + "(Game *self) {self->_" + label + "();}\n")
    out.append("\n")

    out.append("#if NFS_GUEST64\nvoid initGuestFuncs()\n{\n")
    func_idx = 0
    for label, _ in subroutines:
        out.append("\tGuest::registerFunc(Guest::FuncBase + " + str(func_idx) + ", (void *)&" + label + ");\n")
        func_idx += 1
    for name in COM_WRAPPERS:
        out.append("\tGuest::registerFunc(Guest::FuncBase + " + str(func_idx) + ", (void *)&" + name + "_wrap);\n")
        func_idx += 1
    out.append("}\n#else\nvoid initGuestFuncs() {}\n#endif\n")
    func_idx = 0
    for label, _ in subroutines:
        out.append(
            "#if NFS_GUEST64\n#define FH_" + label + " (Guest::FuncBase + " + str(func_idx)
            + ")\n#else\n#define FH_" + label + " ((uint32_t)(uintptr_t)&" + label + ")\n#endif\n"
        )
        func_idx += 1
    for name in COM_WRAPPERS:
        out.append(
            "#if NFS_GUEST64\n#define FH_" + name + " (Guest::FuncBase + " + str(func_idx)
            + ")\n#else\n#define FH_" + name + " ((uint32_t)(uintptr_t)&" + name + "_wrap)\n#endif\n"
        )
        func_idx += 1
    out.append("\n")

    out.append(get_variables(asm))
    out.append("\n")

    for name in sorted(ext):
        num_args, conv, float_args, pointer_args, returns_pointer, returns_void = ext[name]
        line = "extern \"C\" "
        line += ("void *" if returns_pointer else "int32_t") + " " + name + "("
        for i in range(num_args):
            is_this = name in THIS_ARG_EXTERNS and i == 0
            arg_idx = i + 1 if is_this else i
            if arg_idx in float_args:
                typ = "float"
            elif is_this or arg_idx in pointer_args:
                typ = "void *"
            else:
                typ = "int32_t"
            line += typ + " arg" + str(i) + ", "
        if conv == CDECL_VARARG:
            line += "..."
        elif num_args:
            line = line[:-2]
        line += ");\n"
        out.append(line)
    out.append("\n")

    com_ordinals = {}
    x87_depths_by_label = {
        label: analyze_x87_function(code) for label, code in subroutines
    }
    constant_precision_functions = find_constant_precision_functions(
        subroutines, x87_depths_by_label, ext
    )
    local_chop_elision = {
        label: x87_chop_elision_safe(code, depths)
        for label, code in subroutines
        for depths in (x87_depths_by_label[label],)
        if depths is not None
    }

    for sub_label, code in subroutines:
        clear_function = False
        is_chop_helper = sub_label == "__CHP"
        if is_chop_helper:
            code = []
        x87_depths = x87_depths_by_label[sub_label]
        hoisted_precision = sub_label in constant_precision_functions
        func_c = (
            ("FnSmall" if sub_label in small_subs else "Fn")
            + "(void) Game::_" + sub_label + "()\n{\n"
        )
        if x87_depths is not None:
            func_c += "\tdouble x87[8];\n"
            if hoisted_precision:
                func_c += "\tconst bool singlePrecision = fpu.isSinglePrecision();\n"
        for table, owner in jumptables:
            if owner == sub_label:
                func_c += "\t" + table + "\n"
        sub_loc_label = "loc_" + sub_label
        func_c += sub_loc_label + ":\n"
        if is_chop_helper:
            func_c += "\tfpu.chop();\n"

        def get_jump(label: str, unconditional: bool, semicolon_ref):
            # Returns (jmp_string, updated_semicolon)
            semicolon = semicolon_ref
            jmp = ""
            jump_is_subroutine = False
            if sub_label == label:
                jmp = "goto " + sub_loc_label
                jump_is_subroutine = True
            else:
                for s_label, _ in subroutines:
                    if s_label == label:
                        jmp = "_" + label + "();"
                        if not unconditional:
                            jmp = "{\n\t\t" + jmp
                        if not label.startswith("ExitProcess"):
                            if unconditional:
                                jmp += " "
                            else:
                                jmp += "\n\t\t"
                            jmp += "return;"
                            if unconditional:
                                jmp += " //jmp"
                            else:
                                jmp += "\n\t}"
                        jump_is_subroutine = True
                        semicolon = False
                        break
            if not jump_is_subroutine:
                jmp = "goto " + label
            if not unconditional and not jmp.startswith("{"):
                jmp = "\t" + jmp
            return jmp, semicolon

        for i, line in enumerate(code):
            if line.startswith("%"):
                func_c += "#" + line[1:] + "\n"
                continue
            if any(name in line for name in ATOMIC_GUEST_VARIABLES):
                replacement = ATOMIC_GUEST_ACCESSES.get(line)
                if replacement is None:
                    raise TranslationError(
                        "Unsupported atomic guest access in " + sub_label + ": " + line
                    )
                func_c += replacement
                semicolon = False
                continue
            try:
                instr = Instruction(line)
                if instr.label:
                    func_c += instr.label
                else:
                    semicolon = True
                    func_c += "\t"

                    x87_local_code = None
                    if x87_depths is not None and instr.mnemonic in X87_LOCAL_MNEMONICS:
                        x87_local_code = emit_x87_local(instr, x87_depths[i], hoisted_precision)
                    if x87_local_code is not None:
                        func_c += x87_local_code
                    elif len(instr.operands) == 0 and instr.rep:
                        if instr.rep == "rep":
                            func_c += "while (ecx) //rep\n\t{\n\t\t" + instr.mnemonic + "();\n\t\t--ecx;\n\t}"
                        elif instr.rep == "repe":
                            func_c += "while (ecx) //repe\n\t{\n\t\t" + instr.mnemonic + "();\n\t\t--ecx;\n\t\tif (!flags.zf)\n\t\t\tbreak;\n\t}"
                        elif instr.rep == "repne":
                            func_c += "while (ecx) //repne\n\t{\n\t\t" + instr.mnemonic + "();\n\t\t--ecx;\n\t\tif (flags.zf)\n\t\t\tbreak;\n\t}"
                        else:
                            raise TranslationError("Unsupported REP: " + instr.rep)
                    elif instr.mnemonic in ("ret", "retn"):
                        if instr.operands or i + 1 < len(code):
                            if instr.operands:
                                func_c += "esp += " + instr.operands[0].name + "; "
                            func_c += "return"
                    elif len(instr.operands) == 1 and instr.mnemonic == "jmp":
                        label = instr.operands[0].name
                        if "[" not in label:
                            jmp, semicolon = get_jump(label, True, semicolon)
                            func_c += jmp
                        else:
                            if len(label) == 15:
                                label = label[:14] + "/4" + label[14:]
                            else:
                                if len(label) == 17 and label.endswith("*4]"):
                                    label = label[:-3] + "]"
                                else:
                                    raise TranslationError("Unsupported jump")
                            func_c += "goto *" + label
                    elif len(instr.operands) == 1 and instr.mnemonic == "jecxz":
                        func_c += "if (!ecx) //jecxz\n\t\tgoto " + instr.operands[0].name
                    elif len(instr.operands) == 1 and instr.mnemonic in ("push", "pop"):
                        bits = "16" if instr.operands[0].size == 2 else "32"
                        operand = instr.operands[0].name
                        if instr.mnemonic == "push" and operand in sub_names:
                            func_c += "push32(FH_" + operand + ")"
                        else:
                            func_c += instr.mnemonic + bits + "(" + operand.replace("###", bits + "i") + ")"
                    elif len(instr.operands) == 1 and instr.mnemonic == "call":
                        operand = instr.operands[0].name
                        found_sub = False
                        if operand == "__CHP":
                            if x87_depths is not None:
                                if local_chop_elision.get(sub_label, False):
                                    func_c += "//__CHP: fistp truncates"
                                else:
                                    slot = "x87[" + str((-x87_depths[i]) & 7) + "]"
                                    func_c += slot + " = fpu.chopValue(" + slot + "); //__CHP"
                            else:
                                func_c += "fpu.chop(); //__CHP"
                            semicolon = False
                            found_sub = True
                        elif operand in sub_names:
                            func_c += "esp -= 4; _" + operand + "(); esp += 4; //call"
                            semicolon = False
                            found_sub = True
                        if not found_sub:
                            if sub_label in COM_METHODS and is_com_call_operand(operand):
                                ordinal = com_ordinals.get(sub_label, 0)
                                com_ordinals[sub_label] = ordinal + 1
                                methods = COM_METHODS[sub_label]
                                if ordinal >= len(methods):
                                    raise TranslationError(
                                        "Unexpected extra COM call in " + sub_label
                                    )
                                func_c += "call(FH_" + methods[ordinal] + ");"
                                semicolon = False
                            elif operand == "vsprintf_wrap":
                                func_c += (
                                    "eax = guestSprintf((char *)Guest::ptrOf((uint32_t)to32i(esp + 0)), "
                                    "(const char *)Guest::ptrOf((uint32_t)to32i(esp + 4)), "
                                    "(uint32_t)to32i(esp + 8))"
                                )
                            elif operand == "free_wrap":
                                func_c += (
                                    "#if NFS_GUEST64\n\tGuest::freeHandle((uint32_t)to32i(esp + 0));\n"
                                    "#else\n\tfree_wrap((void *)(uintptr_t)to32i(esp + 0));\n#endif"
                                )
                                semicolon = False
                            elif operand not in ext:
                                func_c += "call(" + operand.replace("###", "32i") + ")"
                            else:
                                num_args, conv, float_args, pointer_args, returns_pointer, returns_void = ext[operand]
                                has_this = operand in THIS_ARG_EXTERNS
                                if returns_pointer:
                                    func_c += "eax = gaddr(" + operand + "("
                                elif not returns_void:
                                    func_c += "eax = " + operand + "("
                                else:
                                    func_c += operand + "("

                                def guest_arg(arg_i: int, expr: str) -> str:
                                    arg_idx = arg_i + (1 if has_this else 0)
                                    if operand in FUNC_ARGS and arg_idx in FUNC_ARGS[operand]:
                                        return "(void *)Guest::funcPtr((uint32_t)" + expr + ")"
                                    if arg_idx in pointer_args:
                                        return "(void *)Guest::ptrOf((uint32_t)" + expr + ")"
                                    return expr

                                if num_args:
                                    if has_this:
                                        func_c += "(void *)this, "
                                        num_args -= 1
                                    if conv == WATCOM_FASTCALL:
                                        if num_args == 1:
                                            func_c += guest_arg(0, "eax")
                                        elif num_args == 2:
                                            func_c += guest_arg(0, "eax") + ", " + guest_arg(1, "edx")
                                        else:
                                            raise TranslationError(
                                                "Unsuported argument count for watcom fastcall"
                                            )
                                    else:
                                        more_args = 1 if operand == "fscanf_wrap" else 0
                                        for ai in range(num_args + more_args):
                                            off = str(ai * 4)
                                            arg_idx = ai + (1 if has_this else 0)
                                            if arg_idx in float_args:
                                                expr = "to32f(esp + " + off + ")"
                                            else:
                                                expr = "to32i(esp + " + off + ")"
                                            if operand in HANDLE_ARRAY_ARGS and HANDLE_ARRAY_ARGS[operand][0] == arg_idx:
                                                count_arg = HANDLE_ARRAY_ARGS[operand][1]
                                                func_c += (
                                                    "(void *)guestHandleArray((uint32_t)" + expr
                                                    + ", (uint32_t)to32i(esp + " + str(count_arg * 4) + ")), "
                                                )
                                            else:
                                                func_c += guest_arg(ai, expr) + ", "
                                        func_c = func_c[:-2]
                                func_c += ")"
                                if returns_pointer:
                                    func_c += ")"
                                if (num_args and not operand.startswith("ExitProcess")
                                        and conv == STDCALL):
                                    func_c += "; esp += " + str(num_args * 4)
                    elif len(instr.operands) == 2 and instr.mnemonic in ("mov", "lea"):
                        operands = [instr.operands[0].copy(), instr.operands[1].copy()]
                        is_lea = instr.mnemonic == "lea"
                        if not is_lea:
                            has_from_addr = "###" in operands[1].name
                            repair_operands_sizes(operands)
                            if operands[0].name == operands[1].name:
                                raise TranslationError("Wasting CPU cycles for MOV")
                            if (not has_from_addr and operands[1].name not in REGISTERS
                                    and not ("0" <= operands[1].name[0] <= "9")):
                                n1 = operands[1].name
                                operands[1].name = (
                                    "FH_" + n1 if n1 in sub_names else "gaddr(" + n1 + ")"
                                )
                        else:
                            has_brackets = "[" in operands[1].name and "]" in operands[1].name
                            if (operands[0].name not in REGISTERS
                                    or (not operands[1].name.startswith("to###") and not has_brackets)):
                                raise TranslationError("Bad LEA usage")
                            if not has_brackets:
                                name1 = operands[1].name
                                operands[1].name = name1[6:-1]
                            else:
                                operands[1].name = "&" + operands[1].name
                            if (operands[0].name == operands[1].name
                                    or operands[0].name + "+0" == operands[1].name):
                                raise TranslationError("Wasting CPU cycles for LEA")
                            n1 = operands[1].name
                            operands[1].name = (
                                "FH_" + n1 if n1 in sub_names else "gaddr(" + n1 + ")"
                            )
                        func_c += (
                            operands[0].name + " = " + operands[1].name + "; //"
                            + ("lea" if is_lea else "mov")
                        )
                        semicolon = False
                    elif len(instr.operands) == 2 and instr.mnemonic == "xchg":
                        operands = [instr.operands[0].copy(), instr.operands[1].copy()]
                        repair_operands_sizes(operands)
                        if operands[0].size != operands[1].size:
                            raise TranslationError("XCHG must have the same operand sizes")
                        func_c += "swap(" + operands[0].name + ", " + operands[1].name + ")"
                    elif len(instr.operands) == 2 and instr.mnemonic in ("movsx", "movzx"):
                        operands = [instr.operands[0].copy(), instr.operands[1].copy()]
                        repair_operands_sizes(operands)
                        func_c += operands[0].name + " = "
                        if instr.mnemonic == "movzx":
                            func_c += "(uint" + operands[1].get_bits_str_from_size() + "_t)"
                        func_c += operands[1].name + "; //" + instr.mnemonic
                        semicolon = False
                    elif len(instr.operands) == 1 and instr.mnemonic == "bswap":
                        operand = instr.operands[0]
                        if operand.size != 4 and operand.name not in REGISTERS:
                            raise TranslationError("Bad BSWAP usage")
                        func_c += operand.name + " = bswap_32(" + operand.name + ")"
                    elif len(instr.operands) == 1 and instr.mnemonic == "not":
                        operand = instr.operands[0].name
                        func_c += operand + " = ~" + operand
                    elif len(instr.operands) == 0 and instr.mnemonic == "cwde":
                        func_c += "eax = ax; //cwde"
                        semicolon = False
                    elif len(instr.operands) == 0 and instr.mnemonic == "cdq":
                        func_c += "edx = eax >> 31; //cdq"
                        semicolon = False
                    elif len(instr.operands) == 0 and instr.mnemonic in MNEMONIC_0_ARGS_TO_FN:
                        func_c += instr.mnemonic + "()"
                    elif len(instr.operands) == 1 and instr.mnemonic in MNEMONIC_1_ARGS_TO_FN:
                        func_c += instr.mnemonic + "(" + instr.operands[0].get_name() + ")"
                    elif len(instr.operands) == 2 and instr.mnemonic in MNEMONIC_2_ARGS_TO_FN:
                        operands = [instr.operands[0].copy(), instr.operands[1].copy()]
                        repair_operands_sizes(operands)
                        underscore = ""
                        if operands[1].name not in REGISTERS and not operands[1].name.startswith("to"):
                            first = operands[1].name[0]
                            if operands[1].name in sub_names:
                                operands[1].name = "FH_" + operands[1].name
                            elif ("0" <= first <= "9") or first == "(" or first == "-":
                                operands[1].name = (
                                    "(int" + operands[1].get_bits_str_from_size() + "_t)"
                                    + operands[1].name
                                )
                            else:
                                operands[1].name = "gaddr(" + operands[1].name + ")"
                        if instr.mnemonic in ("xor", "or", "and"):
                            underscore = "_"
                        func_c += (
                            instr.mnemonic + underscore + "(" + operands[0].get_name()
                            + ", " + operands[1].get_name() + ")"
                        )
                    elif instr.mnemonic == "imul":
                        func_c += (
                            instr.mnemonic + instr.operands[0].get_bits_str_from_size()
                            + "(" + instr.operands[0].get_name()
                        )
                        if len(instr.operands) > 1:
                            operands = [instr.operands[0].copy(), instr.operands[1].copy()]
                            repair_operands_sizes(operands)
                            func_c += ", " + operands[1].get_name()
                            if len(instr.operands) == 3:
                                operands[0] = operands[1].copy()
                                operands[1] = instr.operands[2].copy()
                                repair_operands_sizes(operands)
                                func_c += ", " + operands[1].get_name()
                        func_c += ")"
                    elif len(instr.operands) == 1 and instr.mnemonic in ("div", "idiv", "mul"):
                        operand = instr.operands[0]
                        func_c += (
                            instr.mnemonic + operand.get_bits_str_from_size()
                            + "(" + operand.get_name() + ")"
                        )
                    elif instr.mnemonic == "shrd":
                        if len(instr.operands) != 3:
                            raise TranslationError("Incorrect SHRD argument count")
                        operands = [instr.operands[0].copy(), instr.operands[1].copy(), instr.operands[2].copy()]
                        repair_operands_sizes(operands)
                        repair_operands_sizes(operands, 1)
                        func_c += "shrd("
                        for operand in operands:
                            func_c += operand.get_name() + ", "
                        func_c = func_c[:-2]
                        func_c += ")"
                    elif len(instr.operands) == 1 and instr.mnemonic in COND_JMP_TO_FN:
                        jmp, semicolon = get_jump(instr.operands[0].name, False, semicolon)
                        func_c += "if (" + instr.mnemonic + "())\n\t" + jmp
                    elif instr.mnemonic.startswith("f"):
                        count = len(instr.operands)
                        if count == 0:
                            func_c += instr.mnemonic + "()"
                        elif count == 1:
                            operand = instr.operands[0].copy()
                            func_c += instr.mnemonic
                            if operand.name.startswith("st"):
                                if len(operand.name) != 3:
                                    raise TranslationError("Incorrect FPU register index")
                                func_c += "_st(" + operand.name[2:3]
                            else:
                                is_float = (
                                    not instr.mnemonic.startswith("fild")
                                    and not instr.mnemonic.startswith("fist")
                                    and instr.mnemonic not in ("fstcw", "fldcw", "fnstsw")
                                )
                                func_c += "(" + operand.get_name(is_float)
                            func_c += ")"
                        elif count == 2:
                            operand0 = instr.operands[0].name
                            operand1 = instr.operands[1].name
                            if (operand0.startswith("st") and operand1.startswith("st")
                                    and len(operand0) == 3 and len(operand1) == 3):
                                func_c += (
                                    instr.mnemonic + "_st(" + operand0[2:3] + ", " + operand1[2:3] + ")"
                                )
                            else:
                                raise TranslationError(
                                    "Unsupported operands for FPU for 2 operands instructions"
                                )
                        else:
                            raise TranslationError(
                                "Unsupported operand count for FPU: " + str(count)
                            )
                    elif instr.mnemonic in MNEMONIC_MMX:
                        if instr.mnemonic != "emms":
                            clear_function = True
                    else:
                        raise TranslationError("Untranslated instruction")
                    if semicolon:
                        func_c += ";"
                if func_c.endswith("\t;"):
                    func_c = func_c[:-2]
                else:
                    func_c += "\n"
            except TranslationError as e:
                raise TranslationError(line + ": " + str(e)) from e

        if func_c.endswith(":\n"):
            func_c += "\treturn;\n"

        if clear_function:
            idx2 = func_c.find("\n{")
            if idx2 > -1:
                idx2 += 2
                func_c = func_c[:idx2]
                func_c += "\n\t//MMX\n"

        func_c += "}\n"

        if sub_label == "sub_489AE0":
            context_call = "\tpush32(eax);\n\tpush32(FH_StartAddress);"
            if func_c.count(context_call) != 1:
                raise TranslationError("sub_489AE0 context allocation pattern changed")
            func_c = func_c.replace(
                context_call,
                "\t/* The guest sometimes adds a large data offset to this handle\n"
                "\t * (dword_4DB260 = 0xA0000), so keep a full default-size block\n"
                "\t * inside the guest arena; the flat mapping then backs the whole\n"
                "\t * range without an object range. */\n"
                "\tsize_t ctxSize = sizeof(Game) > Guest::ObjDefaultSize ? sizeof(Game) : Guest::ObjDefaultSize;\n"
                "\tGame *new_game_ctx = (Game *)Guest::guestAlloc(ctxSize);\n"
                "\tif (!new_game_ctx)\n"
                "\t{\n"
                "\t\tfprintf(stderr, \"nfs2se: out of guest arena for a Game context\\n\");\n"
                "\t\tabort();\n"
                "\t}\n"
                "\tmemset((void *)new_game_ctx, 0, ctxSize);\n"
                "\tnew (new_game_ctx) Game();\n"
                "\tpush32(gaddr(new_game_ctx));\n"
                "\tpush32(eax);"
            )
        if func_c.count(sub_loc_label) == 1:
            func_c = func_c.replace(sub_loc_label + ":\n", "", 1)

        out.append(func_c)

    out.append("\n" + code2)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    with output_path.open("w", encoding="latin-1", newline="") as output_file:
        output_file.write("".join(out))



def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("asm", nargs="?", help="input assembly (default: src/asm/NFS2SE.asm)")
    parser.add_argument("output", nargs="?", help="output C++ file (default: src/game/NFS2SE.cpp)")
    args = parser.parse_args()
    script_dir = Path(__file__).resolve().parent
    repo_root = script_dir.parents[1]
    asm_path = Path(args.asm) if args.asm else repo_root / "src" / "asm" / "NFS2SE.asm"
    output_path = Path(args.output) if args.output else repo_root / "src" / "game" / "NFS2SE.cpp"
    translate(asm_path, output_path, script_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
