"""Build the Amiga opening with Bartman's GCC toolchain: the shared sources and the compile and link steps."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

from assets import ROOT
import speed_route


SOURCES = (
    'src/engine/player/playerwater.c', 'src/engine/player/playerrope.c',
    'src/engine/mechanisms/grabrope.c', 'src/engine/mechanisms/grabropemotion.c', 'src/engine/mechanisms/moveablebox.c', 'src/engine/mechanisms/crusher.c', 'src/engine/mechanisms/floorspikes.c', 'src/engine/mechanisms/spikeball.c', 'src/engine/mechanisms/checkpointclock.c', 'src/engine/mechanisms/extra.c', 'src/engine/animation.c',
    'src/engine/world.c', 'src/engine/entities.c', 'src/engine/events.c', 'src/engine/mechanisms.c',
    'src/engine/logic.c', 'src/engine/pacing.c', 'src/engine/renderblend.c', 'src/engine/arith.c', 'src/platform/m68k/arith_root.c', 'src/game/enemies.c', 'src/game/deceptus.c',
    'src/platform/amiga/system/runtime.c',
    'src/platform/amiga/system/input.c', 'src/platform/amiga/system/keyboard.c',
    'src/platform/amiga/system/system.c',
)


# the processor options each Amiga target compiles with; a stock A1200 has no maths coprocessor.
MACHINE_CPUS = {'a500': ['-m68000'], 'a1200': ['-m68020', '-msoft-float']}


R_68K_PC32 = 4


def drop_pc_relative_relocations(elf):
    """68020 code branches with 32-bit pc-relative displacements (bra.l), which the linker keeps as
    relocations (--emit-relocs). elf2hunk patches every relocation as if absolute, whatever its type,
    and would send the branch astray. within one section the linked displacement is already right, so
    these entries are removed; across sections (separate hunks) they cannot work at all."""
    import struct
    data = bytearray(elf.read_bytes())
    section_offset = struct.unpack_from('>I', data, 32)[0]
    section_size, section_count = struct.unpack_from('>HH', data, 46)
    sections = [struct.unpack_from('>10I', data, section_offset + index * section_size) for index in range(section_count)]
    symbols = next(section for section in sections if section[1] == 2)  # SHT_SYMTAB
    for index, header in enumerate(sections):
        if header[1] != 4 or header[7] >= section_count or not sections[header[7]][2] & 2:  # SHT_RELA into an allocated section
            continue
        kept = []
        for entry in range(header[4], header[4] + header[5], 12):
            info = struct.unpack_from('>I', data, entry + 4)[0]
            if info & 0xff == R_68K_PC32:
                symbol_section = struct.unpack_from('>H', data, symbols[4] + (info >> 8) * 16 + 14)[0]
                if symbol_section != header[7]:
                    raise ValueError(f'a pc-relative reference at {struct.unpack_from(">I", data, entry)[0]:#x} crosses sections')
                continue
            kept.append(bytes(data[entry:entry + 12]))
        # the kept entries move to the front; the section header's size shrinks to them.
        data[header[4]:header[4] + len(kept) * 12] = b''.join(kept)
        struct.pack_into('>I', data, section_offset + index * section_size + 20, len(kept) * 12)
    elf.write_bytes(bytes(data))


def build_program(sdk, output, sources, report, generated, defines=(), cpu=('-m68000',)):
    """Compile and link the program; defines are extra -D options for every source."""
    sdk, output = sdk.resolve(), output.resolve()
    compiler = sdk / 'opt/bin/m68k-amiga-elf-gcc.exe'
    if not compiler.is_file():
        raise SystemExit('Amiga SDK missing; run python tools/bootstrap_amiga.py')
    objects_dir = output / 'obj'
    objects_dir.mkdir(parents=True, exist_ok=True)
    environment = os.environ.copy()
    environment['PATH'] = str(compiler.parent) + os.pathsep + environment['PATH']
    flags = [*cpu, '-O3', '-flto', '-g', '-nostdlib', '-ffreestanding',
             '-fno-builtin', '-fno-tree-loop-distribute-patterns',
             '-ffunction-sections', '-fdata-sections', '-fomit-frame-pointer',
             '-I' + str(ROOT / 'include'), '-I' + str(generated),
             '-I' + str(ROOT / 'src/platform/amiga'),
             # 68000 arithmetic primitives (include/arith.h), shared with the Mega Drive.
             '-DPLATFORM_ARITH', '-I' + str(ROOT / 'src/platform/m68k'),
             *('-D' + define for define in defines)]
    if os.environ.get('AMIGA_PERFCOUNT') == '1':
        # per-frame renderer counters for a debugger (src/platform/amiga/system/perfcount.h).
        flags.append('-DAMIGA_PERFCOUNT')
    if os.environ.get('DECEPTUS_PACING_LOCKED') == '1':
        # one tick per presentation, for the tick-exact route verifiers (include/deceptus/pacing.h).
        flags.append('-DDECEPTUS_PACING_LOCKED')
    if speed_route.enabled():
        # game speed measurement on the opening route (tools/speed_report.py).
        flags.append('-DSPEED_REPORT')
        sources = [*sources, *speed_route.extra_sources()]
    objects = []
    for source in sources:
        target = objects_dir / (source.stem + '.o')
        platform_flags = ['-Wno-volatile-register-var'] if 'platform' in source.parts else []
        if source.suffix == '.S':
            # 68000 assembler with bare register names (d0, a5), preprocessed for the #defines it shares with C.
            platform_flags = ['-Wa,--register-prefix-optional']
        # keep read-only graphics outside LTO's writable Chip RAM section.
        source_flags = flags
        if source.name in ('opening_content.c', 'amiga_native_assets.c'):
            source_flags = [flag for flag in flags if flag != '-flto']
        if ((source.name in ('rooms.c', 'graphics.c', 'opening_ui.c', 'roomlabel.c', 'system.c') and 'amiga' in source.parts)
                or source.name in ('roomcontent.c', 'renderblend.c')):
            # bound resource/UI, room-load and once-per-picture blend code size so AmigaDOS can load the 1 MiB build.
            source_flags = [flag for flag in flags if flag != '-O3'] + ['-Os']
        if source.name == 'enemies.c':
            # the largest code: -O2 is nearly as fast (about 0.1 fps over the A500 route) and saves the
            # startup memory the A500 lacks.
            source_flags = [flag for flag in flags if flag != '-O3'] + ['-O2']
        if source.name == 'world.c':
            # -O3 clones the body movement for each caller's body size: one copy is as fast.
            source_flags = flags + ['-fno-ipa-cp-clone']
        if source.name == 'grabrope.c':
            # grab rope setup runs at room start (its per-tick motion is grabropemotion.c): small, not fast.
            source_flags = [flag for flag in flags if flag != '-O3'] + ['-Os']
        if source.name == 'playerrope.c':
            # runs only while the player holds a rope, once a tick: -O3 more than doubled it, for about 2.4 KB
            # of startup memory.
            source_flags = [flag for flag in flags if flag != '-O3'] + ['-Os']
        if source.name == 'spikeball.c':
            # -O3 unrolled the swing for both balls, divides and all, for about 800 bytes of startup memory.
            source_flags = [flag for flag in flags if flag != '-O3'] + ['-O2']
        if source.name == 'extra.c':
            # a few hearts in the whole opening, one cheap check a tick each: small, not fast.
            source_flags = [flag for flag in flags if flag != '-O3'] + ['-Os']
        if source.name == 'moveablebox.c':
            # a box at rest costs next to nothing and moves at most a few pixels a tick: small, not fast.
            source_flags = [flag for flag in flags if flag != '-O3'] + ['-Os']
        if source.name in ('ropelink.c', 'ropecache.c', 'ropepieces.c'):
            # rope pieces are worked out only when a rope moved: -O3 unrolled them by about 1.3 KB of startup memory.
            source_flags = [flag for flag in flags if flag != '-O3'] + ['-O2']
        command = [compiler, *source_flags, *platform_flags, '-std=c90',
                   '-Wall', '-Wextra', '-Werror',
                   '-c', source, '-o', target]
        subprocess.run(list(map(str, command)), env=environment, check=True)
        objects.append(target)
    support = sdk.parents[1] / 'template/support/gcc8_a_support.s'
    support_object = objects_dir / 'gcc_support.o'
    subprocess.run([str(compiler), '-m68000', '-c',
                    '-Wa,--register-prefix-optional', str(support),
                    '-o', str(support_object)], env=environment, check=True)
    objects.append(support_object)
    elf = output / 'deceptus-amiga.elf'
    executable = output / 'deceptus-amiga.exe'
    command = [compiler, *flags, '-Wl,--emit-relocs,--gc-sections,-Ttext=0',
               '-Wl,-e,_start,-Map=' + str(output / 'deceptus-amiga.map'),
               *objects, '-o', elf]
    subprocess.run(list(map(str, command)), env=environment, check=True)
    drop_pc_relative_relocations(elf)
    subprocess.run([str(sdk / 'elf2hunk.exe'), str(elf), str(executable)],
                   check=True)
    sizes = subprocess.check_output(
        [sdk / 'opt/bin/m68k-amiga-elf-size.exe', '-A', elf], text=True)
    sections = {}
    for line in sizes.splitlines():
        fields = line.split()
        if len(fields) == 3 and fields[0].startswith('.'):
            sections[fields[0]] = int(fields[1])
    report.update(chip_bytes=sections['.MEMF_CHIP'],
                  static_bytes=sum(sections.get(name, 0) for name in (
                      '.text', '.rodata', '.data', '.MEMF_CHIP', '.bss')),
                  executable_bytes=executable.stat().st_size,
                  sha256=hashlib.sha256(executable.read_bytes()).hexdigest(),
                  compiler=subprocess.check_output([compiler, '--version'],
                                                   text=True).splitlines()[0],
                  emulator_checked=False)
    (output / 'build.json').write_text(json.dumps(report, indent=2) + '\n')
    print(executable)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, default=ROOT /
                        '.tools/amiga-debug/extension/bin/win32')
    parser.add_argument('--data', type=Path, default=ROOT / 'assets/game/data')
    parser.add_argument('--output-dir', type=Path)
    # the opening is the only Amiga scene; the option stays so existing commands keep working.
    parser.add_argument('--scene', choices=('tutorial',), default='tutorial')
    parser.add_argument('--reuse-assets', action='store_true')
    parser.add_argument('--machine', choices=sorted(MACHINE_CPUS), default='a500',
                        help='target machine')
    parser.add_argument('--tick-hz', type=int, choices=(25, 50, 60),
                        help="game tick rate instead of the machine's (the speed measurement uses 60)")
    args = parser.parse_args()
    from build_amiga_opening import build_opening
    build_opening(args.sdk, args.data, args.output_dir or ROOT / 'build/amiga-native-opening', args.reuse_assets,
                  args.machine, args.tick_hz)
