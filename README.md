# mvave_f1

M-VAVE FM-1용 악기를 [fm1-dock](https://github.com/konsumer/fm1-dock) 모듈로 만드는 저장소입니다.
첫 모듈은 **ACID JAM**: 웹앱 ACID JAM BOX의 303 + 606 잼박스를 FM-1로 옮긴 것입니다.

**LATCHKEY**는 누른 건반이 남아 앰비언트를 깔고, 그 위에 멜로디를 쌓는 악기입니다([아래](#latchkey)).

![화면: PLAY, WRITE 303, WRITE 606, 전체 설정](docs/screens.png)

> **상태:** [dist/acidjam.dock](dist/acidjam.dock)이 에뮬레이터 [fm1-emu](https://github.com/joakimeriksson/fm1-emu)의 fm1-dock 1.0.1에서
> 설치·재생됩니다. 실기에서도 버전 1을 돌려 봤습니다(최대 71 %, 체감 끊김 없음). 조작을 새로 짠 버전 3은 에뮬레이터까지만 확인했습니다.

fm1-emu 정밀 모드(`FM1_STRICT=1`, 240 MHz)에서 잰 한 블록(5.8 ms) 대비 최대 사용률. 모두 밀린 블록 0개:

| 조건 | 전체 | 그중 두 번째 코어의 드럼 |
|---|---|---|
| 패턴 A/A | 37 % | 29 % |
| 드럼 D | 56 % | 50 % |
| 드럼 D + 리버브·드라이브·크러시·에코 | 63 % | 51 % |
| 드럼 D, 두 번째 코어를 못 쓰는 기기 | 90 % | - |

기기에서는 `GLO` 화면 오른쪽 위에 `CPU 전체 + 드럼 %`가 나옵니다.

## 조작

303/606 실기의 패턴 PLAY / WRITE 구분을 따릅니다. 버튼의 뜻은 어느 모드에서나 같습니다.
`REC`는 건반의 역할(PLAY ↔ WRITE)을 바꾸고, `SEL`은 `ENV`, `EDIT`, `SEQ`, WRITE가 다룰 기계(303 ↔ 606)를 고릅니다.

![버튼과 노브](docs/controls-buttons.png)

![모드별 건반](docs/controls-keys.png)

건반 불빛: 켜짐은 선택·활성, 흐림은 누를 수 있음, 꺼짐은 쓰지 않음(WRITE 606의 흰 건반에서는 빈 스텝).

- **WRITE 303:** 음, 쉼표, 타이를 누를 때마다 적고 다음 스텝으로 갑니다. 액센트, 슬라이드, `OCT-`/`OCT+`는 방금 적은 스텝에 붙고, 그 스텝은 화면 오른쪽 위에 나옵니다. `SELECT` 노브로 스텝을 골라 고칩니다.
- **WRITE 606:** 검은 건반이나 `SELECT`로 악기를 고르고 흰 건반으로 스텝을 켜고 끕니다. `TAP`은 재생 중에 치면 가장 가까운 스텝에 적습니다.
- 재생 중에 패턴을 고르고 바로 WRITE로 가면, 아직 마디를 기다리는 중이어도 고른 패턴에 적습니다.
- 뮤트한 악기는 불이 흐려집니다. `AC`(액센트)는 볼륨이 따로 없습니다.

MIDI: 10번 채널은 드럼(GM 배치), 나머지는 베이스. 벨로시티 100 이상은 액센트, 겹쳐 치면 슬라이드. 외부 MIDI 클럭·시작·정지를 따라갑니다.
CC 74 컷오프, 71 레조넌스, 81 엔벨로프, 75 디케이, 16 액센트, 17 드라이브, 80 드럼 필터, 83 크러시, 91 리버브.

## 웹앱과 다른 점

- 드럼은 Super 606 킷만 있습니다. 웹앱의 첫 번째 킷(classic)은 옮기지 않았습니다.
- 리버브는 2.4초 컨볼루션 대신 메모리를 적게 쓰는 피드백 방식입니다.
- 하이햇의 배음 흔들림을 32샘플마다 갱신합니다. 음량과 대역별 세기는 원본과 1 dB 안쪽입니다.
- 건반 자유 연주와 303 실시간 녹음은 없습니다. 303은 외부 MIDI로 칠 수 있습니다.
- 확정본(P/O 키)은 `SAVE` 짧게/길게가 대신합니다.

## LATCHKEY

멜로트론, 그랜드 피아노, 해먼드, 무그, [DR⊙NE](https://github.com/MatejGyarfas/drone-fm1)의 합창을 쓰는 모듈입니다.
누른 건반이 계속 울리며 드론을 깔고(최대 8음), 2분까지의 루프에 드론의 코드 진행과 멜로디를 한 겹씩 녹음합니다.

![화면: 합창을 깔고, 멜로디 세 겹을 얹고, 장면을 고르고, 장면 위에 연주](docs/latchkey-screens.png)

> **상태:** [dist/latchkey.dock](dist/latchkey.dock)이 에뮬레이터 [fm1-emu](https://github.com/joakimeriksson/fm1-emu)의 fm1-dock에서
> 설치·재생됩니다(가장 무거운 연주에서 최대 78 %, 밀린 블록 0개). 실기에서는 아직 돌려 보지 않았습니다.

조작, 장면, MIDI, CPU, 출처, 빌드, 테스트는 **[modules/latchkey/README.md](modules/latchkey/README.md)**에 있습니다.

## 빌드와 설치

fm1-dock 체크아웃과 그 툴체인이 필요합니다(fm1-dock의 README 참고).

```bash
export JIELI_TOOLCHAIN=~/.jieli/toolchain
```

```bash
python3 ../fm1-dock/tools/hbmod.py "$PWD/modules/acidjam"
```

`fm1-dock/build/modules/acidjam.dock`이 나오면 fm1-dock 설치 페이지나 `tools/dock.py deploy`로 넣습니다.

## 테스트

gcc, Python(numpy, pillow)만 있으면 됩니다.

```bash
python3 tests/dsp_test.py
```

```bash
python3 tests/pat_test.py
```

```bash
python3 tests/module_test.py --dock ../fm1-dock --out build
```

- `dsp_test`: 303과 606을 원본 C++의 기준 녹음과 비교
- `pat_test`: 같은 시드로 웹앱과 같은 패턴이 나오는지 60,000개 대조(해시). `app.html` 경로를 주면 웹앱 코드와 직접 비교(node 필요)
- `module_test`: 건반·노브·MIDI로 모듈 전체를 연주(박자, 저장, 무작위 조작). `build/demo.wav`와 화면을 남김

## 라이선스

GPL-3.0-only (fm1-dock 모듈). 303은 Robin Schmidt의 Open303, 606은 Matthew Fecher / AudioKit Pro의 Super 606에서 왔고 둘 다 MIT입니다:
[LICENSE-Open303.txt](modules/acidjam/LICENSE-Open303.txt), [LICENSE-Super606.txt](modules/acidjam/LICENSE-Super606.txt).

LATCHKEY의 합창과 잔향은 PHRAGMENTS(Matej Gyarfas)의 DR⊙NE에서 왔고 GPL-3.0입니다([LICENSE-GPL-3.0.txt](modules/latchkey/LICENSE-GPL-3.0.txt)).
멜로트론과 피아노의 재료는 Versilian Studios의 VSCO 2 CE와 VCSL 녹음입니다(CC0).
