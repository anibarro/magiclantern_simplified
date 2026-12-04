# DIGIC generation of each camera

Source: https://en.wikipedia.org/wiki/DIGIC (read 2026-12-04), checked
against `CONFIG_DIGIC_*` in each `platform/*/internals.h`.

ML has no separate `CONFIG_DIGIC_*` for the "+" variants: 4+ builds as
`CONFIG_DIGIC_IV`, 5+ as `CONFIG_DIGIC_V`, 6+ as `CONFIG_DIGIC_VI`.

## Cameras with an ML platform directory (this branch)

| platform | camera | DIGIC (Wikipedia) | ML config | notes |
|---|---|---|---|---|
| 50D.109 | EOS 50D | 4 | DIGIC_IV | |
| 500D.111 | EOS 500D / Rebel T1i | 4 | DIGIC_IV | |
| 550D.109 | EOS 550D / Rebel T2i | 4 | DIGIC_IV | |
| 600D.102 | EOS 600D / Rebel T3i | 4 | DIGIC_IV | |
| 60D.111 | EOS 60D | 4 | DIGIC_IV | |
| 1100D.105 | EOS 1100D / Rebel T3 | 4 | DIGIC_IV | |
| 5D2.212 | EOS 5D Mark II | 4 | DIGIC_IV | |
| 7D.203 | EOS 7D | dual 4 | DIGIC_IV | `7D_MASTER.203` is the second processor |
| 1300D.110 | EOS 1300D / Rebel T6 | 4+ | DIGIC_IV | |
| 650D.104 | EOS 650D / Rebel T4i | 5 | DIGIC_V | |
| 700D.115 | EOS 700D / Rebel T5i | 5 | DIGIC_V | |
| 100D.101 | EOS 100D / Rebel SL1 | 5 | DIGIC_V | |
| EOSM.202 | EOS M | 5 | DIGIC_V | |
| 5D3.113, 5D3.123 | EOS 5D Mark III | 5+ | DIGIC_V | |
| 6D.116 | EOS 6D | 5+ | DIGIC_V | |
| 70D.112 | EOS 70D | 5+ | DIGIC_V | |
| 750D.110 | EOS 750D / Rebel T6i | 6 | DIGIC_VI | |
| 80D.103 | EOS 80D | 6 | DIGIC_VI | |
| 7D2.112 | EOS 7D Mark II | dual 6 | DIGIC_VI | |
| 5DSR.112 | EOS 5DS R | dual 6 | DIGIC_VI | |
| 5D4.133 | EOS 5D Mark IV | 6+ | DIGIC_VI | |
| 200D.101 | EOS 200D / Rebel SL2 | 7 | DIGIC_VII | |
| 77D.110 | EOS 77D | 7 | DIGIC_VII | |
| 6D2.111 | EOS 6D Mark II | 7 | DIGIC_VII | |
| M50.110 | EOS M50 | 8 | DIGIC_VIII | |
| M6II.111 | EOS M6 Mark II | 8 | DIGIC_VIII | |
| 850D.100 | EOS 850D | 8 | DIGIC_VIII | |
| R.180 | EOS R | 8 | DIGIC_VIII | |
| RP.160 | EOS RP | 8 | DIGIC_VIII | |
| R6.150 | EOS R6 | **X** | DIGIC_VIII | built as D8 on purpose; `internals.h`: "Actually, Digic X, see WIP" |
| R5.152 | EOS R5 | X | DIGIC_X | |
| SX70.111, SX740.102 | PowerShot SX70 / SX740 | 8 | DIGIC_VIII | PowerShots (not on the Wikipedia EOS lists checked) |
| XF605.101 | XF605 camcorder | X | DIGIC_X | camcorder (not checked) |

## Other EOS cameras, by generation (Wikipedia)

- DIGIC II: 5D, 30D, 350D
- DIGIC III: 1000D, 450D, 40D; dual: 1D Mark III, 1Ds Mark III
- DIGIC 4: 1200D; dual: 1D Mark IV; 1D X uses one for metering / AF
- DIGIC 4+: 2000D / 1500D, 4000D / 3000D
- DIGIC 5+: dual in 1D X
- DIGIC 6: 760D, (M3, M10 per the section text); dual: 5DS
- DIGIC 6+: dual in 1D X Mark II
- DIGIC 7: M5, M6, 800D, M100
- DIGIC 8: 250D, 90D, M200, M50 Mark II, R100
- DIGIC X: 1D X Mark III, R6 Mark II, R3, R7, R10, R8, R50, R50 V, R6 Mark III;
  R1 and R5 Mark II (also with the DIGIC Accelerator)
