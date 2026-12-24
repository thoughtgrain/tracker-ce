#!/usr/bin/env python3
"""Estimate what a block of the looper's audio costs on the original Tracker.

Runs the engine's real ARM code (build-cost/cost.elf, the device build's compiler and flags)
in a Cortex-M4 emulator, and counts cycles for each block with the processor's published
instruction timings plus a charge for every access to the SDRAM. It's an estimate, not a
measurement: see README.md here for what the model knows and what it guesses.

    python3 tools/cost/cost.py build-cost/cost.elf [--blocks 48] [--csv out.csv]
"""
import argparse
import os
import struct
import sys

from capstone import CS_ARCH_ARM, CS_MODE_MCLASS, CS_MODE_THUMB, Cs
from elftools.elf.elffile import ELFFile
from unicorn import UC_ARCH_ARM, UC_HOOK_BLOCK, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import (UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC, UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_R1,
                               UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_SP)

FLASH, RAM, SDRAM = (0x00000000, 0x100000), (0x1FFF0000, 0x40000), (0x70000000, 0x1000000)
STOP = 0x08000000        # a return to here ends a call
CPU_HZ = 180_000_000     # the MK66 in its high-speed run mode
SAMPLE_RATE = 44117.647
BLOCK = 128
BLOCK_US = BLOCK * 1e6 / SAMPLE_RATE

# Three sets of assumptions for the things the instruction table doesn't settle.
#   branch: cycles to refill the pipeline after a taken branch (the manual says 1 to 3)
#   sdram:  extra cycles per access to the SDRAM. The K66's controller opens and closes the
#           row for each one, several 60 MHz bus clocks, each of them three processor cycles
#   flash:  a factor on everything, for flash wait states the processor's cache doesn't hide
MODELS = {
    'low': dict(branch=1, sdram=9, flash=1.00),
    'likely': dict(branch=2, sdram=15, flash=1.10),
    'high': dict(branch=3, sdram=24, flash=1.30),
}


def instruction_cycles(insn):
    """Cycles for one instruction, not counting a taken branch's refill (Cortex-M4 TRM, table 3-1)."""
    m = insn.mnemonic.split('.')[0]
    ops = insn.op_str
    for suffix in ('eq', 'ne', 'cs', 'hs', 'cc', 'lo', 'mi', 'pl', 'vs', 'vc', 'hi', 'ls', 'ge', 'lt', 'gt', 'le'):
        if len(m) > 3 and m.endswith(suffix) and m[:-2] in KNOWN:
            m = m[:-2]
            break
    registers = ops.count(',') + 1 if '{' in ops else 0
    if '{' in ops and '-' in ops:  # a range inside a list, as in {d8-d15}
        inner = ops[ops.index('{') + 1:ops.index('}')]
        registers = 0
        for part in inner.split(','):
            part = part.strip()
            if '-' in part:
                a, b = part.split('-')
                registers += int(''.join(c for c in b if c.isdigit())) - int(''.join(c for c in a if c.isdigit())) + 1
            else:
                registers += 1
    if m in ('push', 'pop', 'ldm', 'stmdb', 'stm', 'ldmdb', 'vpush', 'vpop', 'vldmia', 'vstmia', 'vldmdb', 'vstmdb'):
        return 1 + registers
    if m in ('ldrd', 'strd'):
        return 3
    if m.startswith(('ldr', 'str')) or m in ('vldr', 'vstr'):
        return 2
    if m in ('tbb', 'tbh'):
        return 2
    if m in ('sdiv', 'udiv'):
        return 7  # 2 to 12, by the operands
    if m in ('mla', 'mls'):
        return 2
    if m in ('vdiv', 'vsqrt'):
        return 14
    if m in ('vmla', 'vmls', 'vnmla', 'vnmls', 'vfma', 'vfms', 'vfnma', 'vfnms'):
        return 3
    return 1


KNOWN = {'b', 'bl', 'bx', 'blx', 'mov', 'mvn', 'add', 'sub', 'rsb', 'and', 'orr', 'eor', 'bic', 'cmp', 'cmn', 'lsl',
         'lsr', 'asr', 'ldr', 'str', 'ldrb', 'strb', 'ldrh', 'strh', 'ldrsh', 'ldrsb', 'mul', 'vmov', 'vadd', 'vsub',
         'vmul', 'vldr', 'vstr', 'vdiv', 'vsqrt', 'vmla', 'vmls', 'vneg', 'vabs', 'vcvt', 'vcmp', 'vcmpe', 'adc', 'sbc'}


class Machine:
    def __init__(self, path):
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        self.cs = Cs(CS_ARCH_ARM, CS_MODE_THUMB | CS_MODE_MCLASS)
        for base, size in (FLASH, RAM, SDRAM):
            self.uc.mem_map(base, size)
        self.uc.mem_map(STOP, 0x1000)
        self.symbols = {}
        with open(path, 'rb') as f:
            elf = ELFFile(f)
            for segment in elf.iter_segments():
                if segment['p_type'] == 'PT_LOAD' and segment['p_filesz']:
                    self.uc.mem_write(segment['p_vaddr'], segment.data())
            for symbol in elf.get_section_by_name('.symtab').iter_symbols():
                self.symbols[symbol.name] = symbol['st_value']
            # Functions by address, for saying where the time went.
            self.functions = sorted((symbol['st_value'] & ~1, symbol['st_size'], symbol.name)
                                    for symbol in elf.get_section_by_name('.symtab').iter_symbols()
                                    if symbol['st_info']['type'] == 'STT_FUNC' and symbol['st_size'])
        self.where = {}    # function name -> [cycles, SDRAM accesses] over everything counted
        self.current = '?'
        # Let the code use the floating-point unit, as the firmware's start-up does.
        self.uc.reg_write(UC_ARM_REG_C1_C0_2, 0xF << 20)
        self.uc.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        self.blocks = {}   # address -> (cycles, instructions, end address)
        self.counting = False
        self.reset()
        if '__libc_init_array' in self.symbols:
            self.call('__libc_init_array')
        else:
            # No C library start-up in the image: run the C++ constructors ourselves, or
            # every member with a starting value begins as zero.
            import struct
            start, end = self.symbols['__init_array_start'], self.symbols['__init_array_end']
            for at in range(start, end, 4):
                self.symbols['__ctor'] = struct.unpack('<I', self.uc.mem_read(at, 4))[0] & ~1
                self.call('__ctor')

    def reset(self):
        self.cycles = self.instructions = self.taken = self.sdram = 0
        self.expected = None

    def read_code(self, address, size):
        return bytes(self.uc.mem_read(address, size))

    def on_block(self, uc, address, size, _):
        if not self.counting:
            return
        entry = self.blocks.get(address)
        if entry is None:
            cycles = count = 0
            for insn in self.cs.disasm(self.read_code(address, size), address):
                cycles += instruction_cycles(insn)
                count += 1
            entry = self.blocks[address] = (cycles, count, address + size, self.function_at(address))
        if self.expected is not None and address != self.expected:
            self.taken += 1
        self.cycles += entry[0]
        self.instructions += entry[1]
        self.expected = entry[2]
        self.current = entry[3]
        self.where.setdefault(entry[3], [0, 0])[0] += entry[0]

    def on_sdram(self, uc, access, address, size, value, _):
        if self.counting:
            self.sdram += 1
            self.where.setdefault(self.current, [0, 0])[1] += 1

    def function_at(self, address):
        import bisect
        i = bisect.bisect_right(self.functions, (address, 1 << 32, '')) - 1
        if i >= 0 and address < self.functions[i][0] + self.functions[i][1]:
            return self.functions[i][2]
        return '?'

    def call(self, name, *args, count=False):
        for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            self.uc.reg_write(register, value & 0xFFFFFFFF)
        self.uc.reg_write(UC_ARM_REG_SP, RAM[0] + RAM[1] - 16)
        self.uc.reg_write(UC_ARM_REG_LR, STOP | 1)
        # The hooks are only in place while a block is being counted: with them on, setting a
        # scenario up would take minutes.
        hooks = []
        if count:
            hooks.append(self.uc.hook_add(UC_HOOK_BLOCK, self.on_block))
            hooks.append(self.uc.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, self.on_sdram,
                                          begin=SDRAM[0], end=SDRAM[0] + SDRAM[1] - 1))
            self.uc.ctl_remove_cache(FLASH[0], FLASH[0] + FLASH[1])  # translated code has no hooks in it
        self.counting = count
        self.uc.emu_start(self.symbols[name] | 1, STOP)
        self.counting = False
        for hook in hooks:
            self.uc.hook_del(hook)
        if count:
            self.uc.ctl_remove_cache(FLASH[0], FLASH[0] + FLASH[1])
        return self.uc.reg_read(UC_ARM_REG_R0)

    def microseconds(self, model):
        m = MODELS[model]
        return (self.cycles + self.taken * m['branch'] + self.sdram * m['sdram']) * m['flash'] / CPU_HZ * 1e6


# Engine::Command, Param and Global, as the engine numbers them (checked against the ELF's
# behaviour below: a scenario that doesn't end up in the state it expects stops the run).
RECORD, PLAYSTOP, SETPARAM, SETGLOBAL, SETPUNCH, SETMOD = 0, 1, 6, 7, 21, 22
PARAMS = 94  # kParamCount: a modulator's link is posted as modulator * PARAMS + knob
P = dict(speed=0, slice=1, wow=2, grain=3, cutoff=8, reso=9, drive=11, crush=12, echo=14, feedback=16,
         motion_depth=19, motion_target=21, space=24, direction=25, live=26, mod=27, ring=29, ring_decay=30,
         density=5, size=4, grain_pitch=7, grains=38, compress=43, noise=44, chorus=82, chorus_model=85, smear=88, fold=89)
G = dict(metronome=1, monitor=4, mod_type=11, cloud_density=31)
PLAYING, OVERDUBBING = 3, 4


class Rig:
    def __init__(self, elf):
        self.m = Machine(elf)
        self.m.call('cost_init')
        self.m.call('cost_input', int(220 / SAMPLE_RATE * 2**32))
        self.post(SETGLOBAL, 0, G['monitor'], 0)
        self.run(2)

    def post(self, command, track=0, a=0, b=0):
        self.m.call('cost_post', command, track, a, b)

    def run(self, blocks):
        self.m.call('cost_run', blocks)

    def param(self, track, name, value):
        self.post(SETPARAM, track, P[name], value)

    def loops(self, count, blocks=172):
        """Record `count` loops of about half a second each; later ones close on the bar line."""
        tracks = range(count) if isinstance(count, int) else count
        for n, track in enumerate(tracks):
            self.post(RECORD, track)
            self.run(blocks if n == 0 else blocks // 2)
            self.post(RECORD, track)
            for _ in range(4 * blocks):
                if self.m.call('cost_state', track) == PLAYING:
                    break
                self.run(1)
            else:
                sys.exit('track %d never started playing (state %d)' % (track + 1, self.m.call('cost_state', track)))
        self.run(8)

    def measure(self, blocks):
        self.run(24)  # let ramps and the first grains settle
        rows = []
        for _ in range(blocks):
            self.m.call('cost_prepare')
            self.m.reset()
            self.m.call('cost_block', count=True)
            rows.append(dict(instructions=self.m.instructions, sdram=self.m.sdram, taken=self.m.taken,
                             **{k: self.m.microseconds(k) for k in MODELS}))
        peak = self.m.call('cost_peak')
        return rows, peak

    def profile(self, blocks, top=8):
        """Where the counted cycles went, by function, with the likely model's SDRAM charge."""
        import subprocess
        m = MODELS['likely']
        total = sum(c + a * m['sdram'] for c, a in self.m.where.values()) or 1
        ranked = sorted(self.m.where.items(), key=lambda item: -(item[1][0] + item[1][1] * m['sdram']))[:top]
        try:
            names = subprocess.run(['c++filt'] + [name for name, _ in ranked], capture_output=True, text=True).stdout.split('\n')
        except OSError:
            names = [name for name, _ in ranked]
        for (name, (cycles, accesses)), pretty in zip(ranked, names):
            share = (cycles + accesses * m['sdram']) / total
            print('      %4.0f%%  %-58s %6d SDRAM accesses a block' % (100 * share, pretty.split('(')[0][:58], accesses / blocks))


def chain(rig, tracks, *names):
    values = dict(filter=('cutoff', 60), reso=('reso', 40), drive=('drive', 50), crush=('crush', 40), echo=('echo', 50),
                  grain=('grain', 100), space=('space', 50), mod=('mod', 60), wow=('wow', 40), ring=('ring', 70), compress=('compress', 60), noise=('noise', 50), chorus=('chorus', 50), ensemble=('chorus_model', 1), smear=('smear', 70), fold=('fold', 60))
    # A loop runs two effects, FX 1 then FX 2 (kFx1Type and kFx2Type, 72 and 73): the first
    # two kinds the names ask for go in, and any more are left out, as on the device.
    kinds = dict(filter=1, reso=1, grain=2, drive=3, compress=3, ring=4, crush=5, noise=5, chorus=7, fold=8)
    wanted = []
    for name in names:
        if name in kinds and kinds[name] not in wanted:
            wanted.append(kinds[name])
    wanted = (wanted + [0, 0])[:2]
    for track in range(tracks):
        rig.post(SETPARAM, track, 72, 0)
        rig.post(SETPARAM, track, 73, wanted[1])
        rig.post(SETPARAM, track, 72, wanted[0])
        for name in names:
            if name in values:
                rig.param(track, *values[name])
        if 'motion' in names:
            rig.post(SETMOD, track, P['cutoff'], 60)
        rig.run(1)  # the command queue holds 64: let the engine take these before the next track's


def scenarios():
    def idle(r): pass
    def one(r): r.loops(1)
    def four(r): r.loops(4)
    def four_filter(r): r.loops(4); chain(r, 4, 'filter', 'reso')
    def four_smear(r): r.loops(4); chain(r, 4, 'grain', 'smear')
    def four_fold(r): r.loops(4); chain(r, 4, 'fold')
    def four_fold_moving(r):
        four_fold(r)
        for t in range(4):
            r.post(SETMOD, t, P['fold'], 40)
        r.run(1)
    def four_chorus(r): r.loops(4); chain(r, 4, 'chorus')
    def four_ensemble(r): r.loops(4); chain(r, 4, 'chorus', 'ensemble')
    def four_color_all(r): r.loops(4); chain(r, 4, 'drive', 'crush', 'compress', 'noise')
    def four_ring(r): r.loops(4); chain(r, 4, 'filter', 'reso', 'ring')
    def four_color(r): r.loops(4); chain(r, 4, 'drive', 'crush')
    def four_echo(r): r.loops(4); chain(r, 4, 'echo')
    def four_space(r): r.loops(4); chain(r, 4, 'space')
    def four_mod(r): r.loops(4); chain(r, 4, 'mod')
    def four_grain(r): r.loops(4); chain(r, 4, 'grain')
    # Clouds in place of the Mod module (type 7), at its default density and with every grain it has.
    def clouds(density, *more):
        def go(r):
            r.loops(4); r.post(SETGLOBAL, 0, G['mod_type'], 7); r.post(SETGLOBAL, 0, G['cloud_density'], density)
            chain(r, 4, 'mod', *more)
        return go
    def one_grain(r): r.loops(1); chain(r, 1, 'grain')
    def cloud(tracks, each, pitch=24):
        def go(r):
            r.loops(tracks)
            for t in range(tracks):
                r.param(t, 'grains', each); r.param(t, 'density', 100); r.param(t, 'size', 60)
                r.param(t, 'grain_pitch', pitch); r.param(t, 'grain', 100)
                r.run(1)
            r.run(200)  # long enough for the cloud to fill
        return go
    def four_chain(r): r.loops(4); chain(r, 4, 'filter', 'reso', 'drive', 'crush', 'echo', 'motion', 'space')
    def four_all(r): r.loops(4); chain(r, 4, 'filter', 'reso', 'drive', 'crush', 'echo', 'motion', 'space', 'mod', 'wow')
    def everything(r): four_all(r); chain(r, 4, 'grain')
    # The modulators' two ends. The dear case first without them, then with every loop's
    # four modulators on six knobs each (the 24 a loop can have), picked to be the knobs
    # whose effects redo their sums when they move: the filter, the resonators, the echo.
    # Depth 1 barely moves anything, so it prices the modulators and the sums the effects
    # redo; depth 40 adds what the movement itself costs (denser grains, the filter's morph).
    def unmoved(r):
        r.loops(4); chain(r, 4, 'filter', 'reso', 'drive', 'crush', 'echo', 'space', 'mod', 'wow', 'ring', 'grain')
        r.run(200)  # the clouds full, so both ends are compared settled
    WORST = [8, 9, 29, 30, 33, 34, 35, 36, 11, 12, 13, 14, 16, 17, 0, 2, 3, 4, 5, 6, 7, 22, 23, 24]
    # Speed, grain Pitch and Slope have a cheap middle (no resampling, no morph) that any
    # movement leaves, the same as a hand on the knob would. PLAIN swaps them for knobs
    # without one, to show the modulators' own cost apart from that.
    PLAIN = [45 if k == 0 else 39 if k == 7 else 37 if k == 33 else k for k in WORST]
    def moved(depth, knobs=WORST):
        def go(r):
            unmoved(r)
            for t in range(4):
                for n, knob in enumerate(knobs):
                    r.post(SETMOD, t, (n % 4) * PARAMS + knob, depth)
                    if n % 8 == 7: r.run(1)
                for m in range(1, 4):
                    r.post(SETPARAM, t, 54 + (m - 1) * 6, m)       # each a different shape
                    r.post(SETPARAM, t, 54 + (m - 1) * 6 + 1, 60 + 10 * m)
                r.run(1)
            r.run(200)
        return go
    # The load guard's two ends for the dearest case: as the guard leaves it with room to
    # spare, and eased as far as it goes (16 grains between the loops, 4 resonators a bank).
    # then with Ring switched off on all four loops, then Grain as well (the last resort).
    def eased(grains, bands, lean):
        def go(r):
            unmoved(r)
            r.m.call('cost_ease', grains, bands, lean)
            r.run(200)
        return go
    def overdub(r):
        four_all(r)
        r.post(RECORD, 0)
        r.run(4)
        if r.m.call('cost_state', 0) != OVERDUBBING:
            sys.exit('track 1 is not overdubbing')
    def overdub_at(speed):
        def go(r):
            four_all(r)
            r.param(0, 'speed', speed)
            r.run(2)
            r.post(RECORD, 0)
            r.run(4)
            if r.m.call('cost_state', 0) != OVERDUBBING:
                sys.exit('track 1 is not overdubbing')
        return go
    def double_speed(r):
        r.loops(4)
        for t in range(4):
            r.param(t, 'speed', 160)
    def live(r):
        r.loops(3)
        r.param(3, 'live', 1)
        chain(r, 4, 'filter', 'reso', 'drive', 'echo', 'space')
    return [
        ('Nothing playing', idle), ('1 loop', one), ('4 loops', four), ('4 loops at double speed', double_speed),
        ('4 loops, Filter on each', four_filter), ('4 loops, Filter with Ring on each', four_ring), ('4 loops, Color on each', four_color),
        ('4 loops, Color with Compress and Noise', four_color_all),
        ('4 loops, Grain with Smear on each', four_smear),
        ('4 loops, Fold on each', four_fold),
        ('4 loops, Fold with a modulator on it', four_fold_moving),
        ('4 loops, Chorus on each', four_chorus),
        ('4 loops, Chorus as Ensemble on each', four_ensemble),
        ('4 loops, all sending to Echo', four_echo), ('4 loops, all sending to Space', four_space),
        ('4 loops, all sending to Mod', four_mod),
        ('4 loops, all sending to Clouds', clouds(72)), ('4 loops, Clouds at full density', clouds(100)),
        ('4 loops, Clouds with Echo and Space too', clouds(72, 'echo', 'space')),
        ('4 loops, Filter Color Echo Space and Clouds', clouds(72, 'filter', 'reso', 'drive', 'crush', 'echo', 'space')), ('1 loop, Grain', one_grain), ('4 loops, Grain on each', four_grain),
        ('1 loop, 16 grains at once', cloud(1, 16)), ('1 loop, 48 grains at once', cloud(1, 48)),
        ('4 loops, 16 grains each (all 64)', cloud(4, 16)),
        ('1 loop, 16 grains pitched up 7', cloud(1, 16, 31)),
        ('4 loops, Filter Color Echo Motion Space', four_chain), ('The same plus Wow and Mod', four_all),
        ('The same, overdubbing one', overdub),
        ('The same, overdubbing one at half speed', overdub_at(100)), ('The same, overdubbing one at double speed', overdub_at(160)), ('3 loops and a live track, chain on', live),
        ('Everything on, Grain too', everything),
        ('Everything on with Ring, no modulators', unmoved),
        ('Everything on with Ring, eased: 16 grains, 4 resonators', eased(16, 4, 0)),
        ('Everything on with Ring, eased: Ring off on all loops', eased(16, 4, 4)),
        ('Everything on with Ring, eased: Ring and Grain off', eased(16, 4, 8)),
        ('Everything on with Ring, 4 modulators a loop on 24 plain knobs, depth 1', moved(1, PLAIN)),
        ('Everything on with Ring, 4 modulators a loop on 24 knobs, depth 1', moved(1)),
        ('Everything on with Ring, 4 modulators a loop on 24 knobs, depth 40', moved(40)),
    ]


def replay(args):
    """Estimate every distinct set-up in a load log, next to what the log measured."""
    import csv
    rows = [r for r in csv.DictReader(l for l in open(args.log) if not l.startswith('#'))]
    if not rows:
        sys.exit('no rows in ' + args.log)

    def key(row):
        return tuple((row['t%d_state' % t], row['t%d_chain' % t], int(row['t%d_grain' % t]) > 0,
                      int(row['t%d_mod' % t]) > 0, int(row['t%d_space' % t]) > 0) for t in range(1, 5))

    # Runs of rows with the same set-up, in the order they happened.
    runs = []
    for row in rows:
        if runs and runs[-1][0] == key(row):
            runs[-1][1].append(row)
        else:
            runs.append((key(row), [row]))

    estimates = {}

    def estimate(k):
        if k in estimates:
            return estimates[k]
        rig = Rig(args.elf)
        looped = [t for t in range(4) if k[t][0] in 'PMOS']
        rig.loops(looped)
        for t in range(4):
            state, chain_, grain, mod, space = k[t]
            if state == 'V':
                rig.param(t, 'live', 1)
            if state == 'S':
                rig.post(PLAYSTOP, t)
            names = []
            if 'T' in chain_: names.append('wow')   # the log can't say which tape knob: Wow is the dear one
            if 'F' in chain_: names += ['filter', 'reso']
            if 'C' in chain_: names += ['drive', 'crush']
            if 'E' in chain_: names.append('echo')
            if 'M' in chain_: names.append('motion')
            if grain: names.append('grain')
            if mod: names.append('mod')
            if space: names.append('space')
            values = dict(filter=('cutoff', 60), reso=('reso', 40), drive=('drive', 50), crush=('crush', 40),
                          echo=('echo', 50), grain=('grain', 100), space=('space', 50), mod=('mod', 60), wow=('wow', 40))
            for name in names:
                if name == 'motion':
                    rig.post(SETMOD, t, P['cutoff'], 60)
                else:
                    rig.param(t, *values[name])
            rig.run(1)
        for t in range(4):
            if k[t][0] in 'OR':
                rig.post(RECORD, t)
        rig.run(4)
        measured, _ = rig.measure(args.blocks)
        estimates[k] = {m: sum(r[m] for r in measured) / len(measured) for m in MODELS}
        return estimates[k]

    block_us = BLOCK_US
    print('%s: %d rows, %d set-ups in a row\n' % (args.log, len(rows), len(runs)))
    print('%9s %5s  %-31s %22s  %s' % ('from', 'rows', 'loops: state and chain', 'estimate low/likely/high', 'logged average, worst'))
    ratios = []
    for k, group in runs:
        e = estimate(k)
        load = sum(int(r['load_us']) for r in group) / len(group)
        peak = max(int(r['peak_us']) for r in group)
        over = sum(int(r['over']) for r in group)
        text = ' '.join('%s:%s%s%s%s' % (s_, c, 'g' if g else '', 'm' if m else '', 's' if sp else '') for s_, c, g, m, sp in k)
        logged = 'not measured (a simulator log)'
        if load > 5:
            logged = '%3.0f%%, %3.0f%%%s' % (100 * load / block_us, 100 * peak / block_us, ', %d dropouts' % over if over else '')
            if len(group) >= 3:
                ratios.append(load / e['likely'])
        print('%8.0fs %5d  %-31s %6.0f%% / %3.0f%% / %3.0f%%   %s' % (
            int(group[0]['ms']) / 1000, len(group), text, *(100 * e[m] / block_us for m in MODELS), logged))
        sys.stdout.flush()
    if ratios:
        ratios.sort()
        print('\nMeasured against the likely estimate: median %.2f, from %.2f to %.2f over %d set-ups.' % (
            ratios[len(ratios) // 2], ratios[0], ratios[-1], len(ratios)))
        print('A median near 1 means the model fits; otherwise it is the factor to put the estimates right by.')
    else:
        print('\nThis log has no measured load (the simulator writes 0), so there is nothing to compare with yet.')


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('elf')
    parser.add_argument('--blocks', type=int, default=48, help='blocks measured per scenario')
    parser.add_argument('--csv', help='write every scenario as a row')
    parser.add_argument('--profile', action='store_true', help='under each scenario, the functions that cost the most')
    parser.add_argument('--log', help='a load log from the System page: estimate each set-up in it, next to what it measured')
    parser.add_argument('--only', help='run scenarios whose name contains this')
    args = parser.parse_args()
    if args.log:
        return replay(args)

    print('Estimated cost of one audio block on the original Tracker (%d Hz Cortex-M4, %.0f us a block).' % (CPU_HZ, BLOCK_US))
    print('An estimate from emulated code, not a measurement on a device.\n')
    print('%-42s %9s %7s   %s' % ('', 'instr.', 'SDRAM', 'share of a block: low / likely / high, and the worst block'))
    lines = ['scenario,instructions,sdram_accesses,branches_taken,low_us,likely_us,high_us,worst_likely_us,block_us,peak']
    for name, setup in scenarios():
        if args.only and args.only.lower() not in name.lower():
            continue
        rig = Rig(args.elf)
        setup(rig)
        rows, peak = rig.measure(args.blocks)
        mean = {k: sum(r[k] for r in rows) / len(rows) for k in rows[0]}
        worst = max(r['likely'] for r in rows)
        print('%-42s %9d %7d   %3.0f%% / %3.0f%% / %3.0f%%   worst %3.0f%%' % (
            name, mean['instructions'], mean['sdram'], *(100 * mean[k] / BLOCK_US for k in MODELS), 100 * worst / BLOCK_US))
        lines.append('"%s",%d,%d,%d,%.0f,%.0f,%.0f,%.0f,%.0f,%d' % (
            name, mean['instructions'], mean['sdram'], mean['taken'], mean['low'], mean['likely'], mean['high'], worst, BLOCK_US, peak))
        if args.profile:
            rig.profile(args.blocks, top=int(os.environ.get("COST_TOP", "8")))
        sys.stdout.flush()
    if args.csv:
        open(args.csv, 'w').write('\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
