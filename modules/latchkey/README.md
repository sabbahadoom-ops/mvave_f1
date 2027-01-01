# LATCHKEY

누른 건반이 그대로 남아 앰비언트를 깔고, 그 위에 멜로디를 한 겹씩 쌓는 M-VAVE FM-1용 악기입니다. [fm1-dock](https://github.com/joakimeriksson/fm1-dock) 모듈입니다.
멜로트론, 그랜드 피아노, 해먼드, 무그, 그리고 [DR⊙NE](https://github.com/MatejGyarfas/drone-fm1)의 합창을 씁니다.

![화면: 합창을 깔고, 멜로디 세 겹을 얹고, 장면을 고르고, 장면 위에 연주](../../docs/latchkey-screens.png)

> **상태:** [dist/latchkey.dock](../../dist/latchkey.dock)이 에뮬레이터 [fm1-emu](https://github.com/joakimeriksson/fm1-emu)의 fm1-dock(2026-12-30 소스와 0.7)에서 MIDI로 설치되고 재생됩니다.
> **실기에서는 아직 돌려 보지 않았습니다.** 소리도 원본 녹음, DR⊙NE와 비교한 측정값으로 맞춘 것이라, 귀로 듣고 다듬을 여지가 있습니다.

## 처음 켜면

1. 건반을 몇 개 누릅니다. 손을 떼도 합창이 계속 울립니다. 같은 건반을 다시 누르면 그 음만 꺼집니다.
2. `ARP`를 누르면 MELODY로 바뀝니다. 이제 건반은 누르는 동안만 피아노로 울립니다.
3. `REC`를 누르고 연주한 뒤, 마디가 끝날 때 `REC`를 다시 누릅니다. 그 길이로 반복되면서 다음 겹을 받습니다. `PRESETS`로 악기를 바꿔 계속 얹습니다.
4. `SAVE`를 누르고 흰 건반 1–7 중 하나를 누르면 만들어 둔 장면이 나옵니다.

## 조작

![버튼과 노브, 멜로디 쌓기, 건반 나누기](../../docs/latchkey-controls.png)

- **드론:** 여덟 음까지 걸립니다. 아홉 번째를 누르면 가장 먼저 건 음이 빠집니다. 걸린 음은 걸 때의 악기를 지키므로, `PRESETS`로 악기를 바꿔 가며 걸면 섞입니다(한 건반에 여러 악기도 됩니다). 끌 때는 그 악기로 돌아가 같은 건반을 누르거나, `ARP`를 길게 눌러 모두 끕니다.
- **루프:** 최대 2분, 128음, 12겹. 음마다 녹음할 때의 악기를 지킵니다. 녹음되는 것은 멜로디뿐이라, 드론에서 `REC`를 누르면 멜로디로 넘어갑니다. 길이는 `REC`를 누른 순간으로 정해지고 MIDI 클럭은 따르지 않습니다.
- **잔향:** `SELECT`로 꼬리를 1.5초에서 1시간까지 늘립니다. 맨 왼쪽은 잔향 없음(`DRY`). `FX`를 길게 누르면 지금 울리는 잔향이 얼어붙어 계속 남고, 그 뒤의 연주는 새 잔향으로 들어갑니다.
- **나누기:** `SEQ`로 건반을 나누면 양쪽이 각자의 옥타브와 악기를 씁니다. 노브가 어느 쪽에 붙는지는 그대로 `ARP`가 정합니다.
- fm1-dock의 TRANSPOSE, 스케일 잠금, 아르페지오가 건반에 그대로 적용됩니다.

### 노브 1–4

`HOME`과 `EDIT`는 지금 고른 악기의 음색 여덟 개입니다.

| | 버튼 | 노브 1 | 노브 2 | 노브 3 | 노브 4 |
|---|---|---|---|---|---|
| **멜로트론** | HOME | TAPE: 플루트 ↔ 현악 | TONE: 밝기 | WOW: 모터의 흔들림 | AGE: 낡은 테이프 |
| | EDIT | SPREAD: 두 헤드의 간격 | HALF: 반속 | PULL: 테이프에 속도가 붙는 시간 | LEVEL |
| **피아노** | HOME | BRIGHT: 밝기 | RING: 울림 길이, `EVER`는 줄지 않음 | REPEAT: 스스로 다시 치는 간격 | DETUNE |
| | EDIT | KNOCK: 해머 소리 | WIDTH: 좌우 폭 | TOUCH: 세기 반응 | LEVEL |
| **해먼드** | HOME | BARS: 드로바 조합 | PERC: 퍼커션 | LESLIE: 정지 / 느림 / 빠름 | DRIVE: 진공관 |
| | EDIT | SUB: 한두 옥타브 아래 | CLICK: 건반 접점 | VIB: 스캐너 비브라토 | LEVEL |
| **무그** | HOME | CUTOFF | RESO | ENV: 필터 엔벨로프 | WAVE: 삼각 – 톱니 – 펄스 |
| | EDIT | DETUNE | SUB | DECAY | LEVEL |
| **합창** | HOME | VOWEL: U – O – A – E – I | CHOIR: 몇 사람 ↔ 홀 가득 | SWELL: 부풀고 잦아듦 | MOVE: 모음이 스스로 움직임 |
| | EDIT | THROAT: 거인 ↔ 아이 | HARM: 히자즈 음계의 세 성부 | GHOST: 한 옥타브 위 가성 | LEVEL |

| 버튼 | 노브 1 | 노브 2 | 노브 3 | 노브 4 |
|---|---|---|---|---|
| ENV | ATTACK: 4 ms–10초 | RELEASE: 30 ms–22초 | GLIDE (멜로디만) | VOICES: 폴리 / 모노 (멜로디만) |
| LFO | 드론 SWELL, 멜로디 VIBRATO | RATE | DRIFT: 음정이 떠다님 | PAN: 음마다 좌우로 |
| FX | SPACE: 이 파트를 잔향으로 | ECHO: 이 파트를 에코로 | TIME: 60 ms–1.2초 | REPEATS: 에코 반복 |
| GLO | DARK: 전체를 어둡게 | SPLIT: 나누는 건반 | DRONE: 드론의 MIDI 채널 | TUNE: ±50센트 |

## 장면과 저장

`SAVE`를 짧게 누르고 흰 건반을 누르면 불러오고, `SAVE`를 누른 채 흰 건반을 누르면 저장합니다(건반 없이 길게 눌렀다 떼면 취소). 장면에는 두 파트의 설정, 걸린 음, 루프가 모두 들어갑니다.

| 건반 | 장면 | 드론 | 멜로디 |
|---|---|---|---|
| 1 | CATHEDRAL | 합창 | 피아노 |
| 2 | TAPES | 멜로트론 현악 | 멜로트론 플루트 |
| 3 | GRAND | 스스로 다시 치는 피아노 | 합창 |
| 4 | VESPERS | 해먼드 | 멜로트론 |
| 5 | VOYAGE | 무그 | 무그 리드(모노, 글라이드) |
| 6 | MONKS | 낮은 합창 | 반속으로 도는 플루트 |
| 7 | ALL FIVE | 다섯 악기를 함께 | 무그 리드 |
| 8 | BLANK | 비어 있음(합창) | 피아노 |

- 불러오면 지금 걸린 음과 루프가 그 장면의 것으로 바뀝니다. 남기고 싶으면 먼저 저장하세요.
- 공장 장면 위에도 저장됩니다. 백업과 복원은 [fm1-dock 설치 페이지](https://joakimeriksson.github.io/fm1-dock/)의 Presets 칸에서 합니다. 거기서 LATCHKEY를 `Delete`하고 다시 시작하면 공장 장면 여덟 개로 돌아갑니다(내 장면도 지워집니다).
- 저장하는 순간 소리가 잠깐 내려갔다 돌아옵니다. 플래시에 쓰는 약 0.1초 동안 FM-1이 소리를 낼 수 없기 때문입니다.
- 전원을 켜면 마지막 설정으로 조용히 시작합니다. 걸린 음과 루프는 장면으로 저장해야 남습니다.
- 마지막 설정은 소리가 멎은 뒤에 기록됩니다. 드론이 울리는 채로 전원을 끄면 그 사이 바꾼 설정은 남지 않습니다.
- `TUNE`과 드론 채널은 기기의 설정이라 장면을 불러도 바뀌지 않습니다.

## MIDI

- **드론 채널**(기본 2번): 노트 온이 음을 걸고, 같은 음의 다음 노트 온이 끕니다. 노트 오프는 무시합니다.
- **나머지 채널**: 멜로디.

| CC | |
|---|---|
| 1 | 비브라토(멜로디) |
| 7 | 파트 음량 |
| 20–27 | 그 파트 악기의 음색 여덟 개 (HOME 1–4, EDIT 1–4) |
| 64 | 페달(멜로디) |
| 91, 94 | 잔향, 에코로 보내는 양 |
| 120, 123 | 모든 음 끄기 |

피치 벤드는 ±2반음입니다.

## CPU

fm1-emu 정밀 모드(`FM1_STRICT=1`, 240 MHz)에서 잰 한 블록(5.8 ms) 대비 최대 사용률입니다.

| 조건 | 전체 | 그중 두 번째 코어의 드론 | 밀린 블록 |
|---|---|---|---|
| 장면 1–7에 멜로디 여섯 음 | 38–60 % | 12–40 % | 0 |
| 무그 드론 8음 + 무그 멜로디 12음 | 77 % | 46 % | 0 |
| 합창 드론 8음 + 무그 멜로디 12음 (가장 무거움) | 78 % | 21 % | 0 |
| 무그 8 + 12음, 두 번째 코어를 못 쓰는 기기 | 97 % | - | 0 |
| 무그 8 + 12음, 클럭을 180 MHz로 낮춤 | 96 % | - | 0 |
| 무그 8 + 12음, 클럭을 140 MHz로 낮춤 | 137 % | - | 처음 8개(46 ms) |

아래 세 줄은 에뮬레이터보다 느린 기기를 흉내 낸 것입니다. 엔진이 블록마다 자기 시간을 재서, 넘칠 것 같으면 가장 안 들리는 음부터 줄입니다.
드론 음이 이렇게 빠지면 화면에 `CPU FULL`이 나오고 그 건반의 불도 꺼집니다. `GLO` 화면 오른쪽 위의 `CPU 전체 + 드론 %`가 지금 값입니다.

## 무엇으로 만들었나

- **멜로트론:** 실제 멜로트론의 녹음은 쓰지 않았습니다. 흔히 도는 녹음은 팔 수 없다는 조건이 붙어 GPL과 맞지 않습니다. 대신 같은 방식으로 한 음씩 길게 녹음된 CC0 플루트와 현악 합주를 테이프처럼 가공했습니다. 진짜와 달리 8초에서 끊기지 않습니다.
- **그랜드 피아노:** 스타인웨이 B의 CC0 녹음에서 배음(음마다 최대 30개)의 세기와 두 단계로 줄어드는 모양을 뽑아 다시 합성하고, 남은 해머와 케이스 소리를 얹습니다.
- **해먼드:** 톤휠 91개, 드로바, 퍼커션, 스캐너 비브라토, 진공관, 레슬리의 모델.
- **무그:** 오실레이터 세 개와 사인 서브, 4극 래더 필터.
- **합창과 잔향:** DR⊙NE에서 옮겼습니다. 합창은 원본 펌웨어의 소리와 배음별로 1.1 dB rms 안쪽입니다.

## 설치, 빌드, 테스트

**설치:** [latchkey.dock](../../dist/latchkey.dock)을 [fm1-dock 설치 페이지](https://joakimeriksson.github.io/fm1-dock/#console)의 Console → Deploy a module에 넣거나, fm1-dock 체크아웃에서 이렇게 보냅니다.

```bash
uv run --with python-rtmidi tools/dock.py deploy ../mvave_f1/dist/latchkey.dock
```

212 KiB로 큰 모듈이라, 다른 추가 모듈이 많으면 기기에 자리가 모자랄 수 있습니다. ACID JAM과는 함께 들어갑니다.

**빌드:** fm1-dock 체크아웃과 그 툴체인이 필요합니다([준비](../../README.md#빌드와-설치)). 결과는 `fm1-dock/build/modules/latchkey.dock`입니다.

```bash
python3 ../fm1-dock/tools/hbmod.py "$PWD/modules/latchkey"
```

**테스트:** gcc와 Python(numpy, scipy, pillow)이 필요합니다. 다섯 악기의 음정·음량·잡음, 루프, 잔향, 느린 기기에서 음을 줄이는 동작, 건반·노브·MIDI·저장, 무작위 조작을 봅니다. 데모와 화면이 `build/latchkey/`에 남습니다. `--drone`에 DR⊙NE 체크아웃을 주면 합창을 원본과 비교합니다.

```bash
python3 tests/latchkey_test.py --dock ../fm1-dock --out build/latchkey
```

**녹음 데이터**(`lk_data.c`)는 VSCO 2 CE와 VCSL 체크아웃에서 다시 만들 수 있습니다.

```bash
OPENBLAS_NUM_THREADS=1 python3 tools/latchkey_data.py ../VSCO-2-CE ../VCSL
```

## 라이선스

GPL-3.0-only ([LICENSE-GPL-3.0.txt](LICENSE-GPL-3.0.txt)).

- 합창과 잔향: [DR⊙NE](https://github.com/MatejGyarfas/drone-fm1), Copyright (C) 2026 PHRAGMENTS (Matej Gyarfas), GPL-3.0. 잔향의 올패스 길이는 Mutable Instruments Clouds(Emilie Gillet, MIT)에서 온 것입니다.
- 플루트와 현악: [VSCO 2 Community Edition](https://github.com/sgossner/VSCO-2-CE), 피아노: [VCSL](https://github.com/sgossner/VCSL). 둘 다 Versilian Studios, CC0 1.0.

이 모듈은 Mellotron, Steinway, Hammond, Leslie, Moog와 관계가 없습니다. 이름은 어떤 악기를 본떴는지 알리려고 썼습니다.
