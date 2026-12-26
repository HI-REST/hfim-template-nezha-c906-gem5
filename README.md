# hfim-template-nezha-c906-gem5

A ready-to-run HFIM setup for the Allwinner Nezha C906 on gem5: RISC-V
RV64, the C906 as gem5's in-order MinorCPU with its own L1 caches and no
L2. It runs on `hfim-sim-gem5`, gem5 23.0 with HFIM's fault injectors,
and reaches what QEMU cannot: the caches, the coherence protocol between
two harts, and a non-volatile main memory.

It pairs with `hfim-template-nezha-c906-qemu`: the same chip and the same
fibonacci program, so a campaign here and its twin there compare.

Start a campaign repository of your own from it with `hfim init`, which
copies this template into a new git repository. The copy is yours to
version; the tool, the simulator and the SDK are pinned by name and version
in `hfim.yaml`, not vendored, and `hfim template update` brings in this
template's later fixes.

## From install to first campaign

Install hfim first: the [manual](https://hi-rest.github.io/hfim/manual/README.html)
names the version to use, and the
[gem5 backend](https://hi-rest.github.io/hfim/backends/gem5.html) page
covers what this simulator adds. Then:

    hfim init nezha-c906-gem5 my-campaigns
    cd my-campaigns
    hfim setup
    hfim run campaigns/fibonacci/register.yaml

`hfim setup` installs what `hfim.yaml` pins, `hfim-sim-gem5` and
`hfim-sdk`, into `~/.hfim`, and `hfim doctor` says what is still missing.
The simulator is the long step, once per machine: `hfim setup` downloads
its image, which takes minutes. Only `hfim setup --from-source`, or a
download that fails, compiles gem5 here, twice (once per memory system),
which can take a couple of hours on a laptop.

`hfim run` builds the benchmark first. On gem5 a benchmark is a static
Linux program that gem5 runs in syscall emulation, so there is no boot
code here: hfim-sdk builds it for the `gem5-se` target with the compiler
the `hfim-sim-gem5` image carries (`riscv64-linux-gnu-gcc`), inside that
image, on a Mac as on a Linux server. The ELF lands at
`benchmarks/fibonacci/build/fibonacci_riscv64_gem5.elf`.

Then it measures the golden run: the same benchmark with no fault, whose
variables every injected run is compared against. Then ten single-bit
flips land in the integer registers, and
`results/<campaign-id>/injections.csv` tells you what each one did.

Before anything is built, the start line says what gem5 will build and
who chose it:

    machine: cpu MinorCPU at 1GHz, L1I 32kB 2-way, L1D 32kB 4-way, no L2, 64 B lines, 256MB memory (board.yaml)

## What the board sets on gem5

`board.yaml` is the machine gem5 builds, as `emulation:` is the machine
QEMU builds in the QEMU template. gem5 reads from it:

| Board property | gem5 | Here |
|---|---|---|
| `cpu.model` | the CPU model | `MinorCPU`, in order, as the C906 is |
| `cpu.clock` | the clock of the CPU and its L1s | `1GHz`, the D1's C906 |
| `cache.line_size` | the line size | 64 B |
| `cache.l1i`, `cache.l1d` | each L1's size and associativity | 32 kB 2-way, 32 kB 4-way |
| `cache.l2` | whether there is an L2, and its size | none: the L1s sit on the memory bus |
| `memory.size` | the memory gem5 is given | `256MB`, as the QEMU twin |

A campaign that states `cpu_model`, `cpu_clock`, `cache_config` or
`memory_size` wins over the board, and the start line says so. The rest
of `board.yaml` describes the chip for a reader. On Ruby the protocol
(MESI Two Level) always has an L2; the board's L1s are still the C906's,
and the start line names Ruby's L2.

## What is in here

| Path | What it is |
|---|---|
| `hfim.yaml` | what this template is and what it pins: core range, simulator, SDK, board |
| `board.yaml` | the C906 board description hfim reads |
| `benchmarks/fibonacci/` | a 64-number Fibonacci chain: `main.c`, and nothing else |
| `benchmarks/mmult/` | a 16x16 integer matrix product |
| `benchmarks/pingpong/` | two harts handing one variable back and forth, then a sweep through main memory, for Ruby |
| `nvmain/PCM_ISSCC_2012_4GB.config` | the NVMain phase-change memory the nvm_tags campaign runs on |
| `campaigns/<benchmark>/<benchmark>.yaml` | what every campaign of a benchmark shares: the benchmark and what to observe |
| `campaigns/nvmain.yaml` | NVMain as main memory, for a campaign on Ruby |
| `campaigns/fibonacci/`, `campaigns/mmult/` | the classic memory system: `register.yaml`, `memory.yaml`, `cache_l1d.yaml`, `cache_l1i.yaml`, `cache_tag.yaml` |
| `campaigns/pingpong/` | Ruby with two harts: `ruby_mshr.yaml`, `ruby_tbe.yaml`, `ruby_directory.yaml`; and `nvm_tags.yaml`, Ruby with NVMain main memory |

    campaigns/
      nvmain.yaml
      fibonacci/
        fibonacci.yaml       included by every campaign beside it
        register.yaml
        memory.yaml
        cache_l1d.yaml
        cache_l1i.yaml
        cache_tag.yaml
      mmult/
        mmult.yaml
        register.yaml  memory.yaml  cache_l1d.yaml  cache_l1i.yaml  cache_tag.yaml
      pingpong/
        pingpong.yaml        the benchmark, its two harts, its target variable
        ruby_mshr.yaml
        ruby_tbe.yaml
        ruby_directory.yaml
        nvm_tags.yaml        includes pingpong.yaml and ../nvmain.yaml

A campaign file names the files it shares settings with under `include:`,
by paths relative to itself. The file you run wins: an included file only
fills what the campaign leaves unset, and among the files of one
`include:` list the first one listed wins.

Every campaign states its `simulator_backend` (`gem5` for the classic
memory system, `gem5-ruby` for Ruby) and a `timeout` in seconds, which
caps each injection and the golden run. None states an `injection_mode`:
gem5 counts the instructions it commits and fires at the drawn count.

A memory campaign names its window by a symbol (`target_variable:
result`), never by an address: hfim reads the address and size from
the built ELF. A section would not do on gem5, where `.bss` holds glibc's
variables as well as the benchmark's.

## The memory systems

- **Classic** (`simulator_backend: gem5`): one MinorCPU, its L1I and L1D,
  no L2, gem5's DDR3. Register, memory and L1 faults.
- **Ruby** (`simulator_backend: gem5-ruby`): the MESI Two Level protocol
  with two harts (`num_cores: 2` in `pingpong.yaml`). A coherence fault
  needs a line that moves between caches, which one hart never makes.
  gem5 starts the second hart when the benchmark calls `clone()`, so
  `pingpong` starts it itself; `benchmarks/pingpong/main.c` says how.
- **Ruby with NVMain** (`campaigns/nvmain.yaml`): Ruby's directory in front
  of a phase-change memory modelled by NVMain. `nvm_tags` corrupts the tag
  store NVMain keeps, and a lost writeback is read back stale.

## Adding your own benchmark

Copy `benchmarks/fibonacci` and edit `main.c`: call `fim_init()` where
the measured work begins and `fim_exit(0)` where it ends; anything you
want compared must be a file-scope `volatile` so it survives to the end.
A gem5 benchmark is an ordinary Linux program: it may use the C library,
and it has no UART; what a campaign compares is its variables. A
benchmark directory holds code only. Then copy `campaigns/fibonacci/`
too: in its `fibonacci.yaml` (renamed after your benchmark), set
`benchmark:` and name those variables under `observable_outputs`, and the
campaigns beside it include it.

## Results

The small tier of a campaign is committed with your campaign repository: `injections.csv`,
the faultlist, metadata, provenance, the report. That is what makes a run
readable and comparable months later.

The per-injection tree (gem5's `m5out/`, state dumps, logs) is large and
stays out of git. Send it to a store and the manifest records where:

    hfim results --store ssh://user@host/srv/fim/archive push <campaign-id> results/<campaign-id>
    hfim results --store ssh://user@host/srv/fim/archive fetch <campaign-id> ./restored

Set `results_store:` in `hfim.yaml` and the `--store` flag becomes optional.

To run a campaign on a server instead of here, `hfim run --on lab
campaigns/pingpong/ruby_mshr.yaml`, with `lab` a server you have set up.

## Other templates

`hfim-template-nezha-c906-qemu` for the same C906 on QEMU, and
`hfim-template-polarfire-zephyr-qemu` for the PolarFire U54 with Zephyr.

## Changelog

1.3.0 pins hfim-sim-gem5 23.9.0 so the memory campaigns can run. Use hfim 1.26.0 or later. For standalone `hfim build` to use the pinned compiler, use hfim 1.27.0.
