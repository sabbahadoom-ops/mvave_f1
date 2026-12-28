# mvave_f1

M-VAVE FM-1용 악기를 [fm1-dock](https://github.com/konsumer/fm1-dock) 모듈로 만드는 저장소입니다.
첫 모듈은 **ACID JAM**: 웹앱 ACID JAM BOX의 303 + 606 잼박스를 FM-1로 옮긴 것입니다.

![화면: 303, 드럼 이펙트, 드럼 편집, 믹스](docs/screens.png)

> **상태:** [dist/acidjam.dock](dist/acidjam.dock)이 에뮬레이터 [fm1-emu](https://github.com/joakimeriksson/fm1-emu)의 fm1-dock 1.0.1에서
> 설치·재생됩니다. 실기에서는 아직 돌려 보지 않았습니다.

fm1-emu 정밀 모드(`FM1_STRICT=1`, 240 MHz)에서 잰 한 블록(5.8 ms) 대비 최대 사용률. 모두 밀린 블록 0개:

| 조건 | 전체 | 그중 두 번째 코어의 드럼 |
|---|---|---|
| 패턴 A/A | 37 % | 29 % |
| 드럼 D | 56 % | 50 % |
| 드럼 D + 리버브·드라이브·크러시·에코 | 63 % | 51 % |
| 드럼 D, 두 번째 코어를 못 쓰는 기기 | 90 % | - |

기기에서는 `GLO` 화면 오른쪽 위에 `CPU 전체 + 드럼 %`가 나옵니다.

## 조작

| 누르는 것 | 하는 일 |
|---|---|
| 흰 건반 16개 | 스텝 1–16. 빈 스텝은 켜고, 켜진 스텝은 짧게 누르면 끔 |
| 흰 건반을 누른 채 노브 1–4 | 그 스텝의 음, 옥타브, 액센트, 슬라이드 (베이스) |
| 검은 건반 1–4 / 5–8 | 베이스 A–D / 드럼 A–D. 재생 중에는 다음 마디에 바뀜 |
| 검은 건반 9 / 10 / 11 (누르는 동안) | 베이스 에코 던지기 / 드럼 에코 던지기 / 킥 빼기 |
| `PLAY` | 재생·정지. 0.5초 누르면 마디 끝에서 마지막 한 방 치고 정지 |
| `SEL` | 베이스 ↔ 드럼 편집 전환 |
| `SEQ` / `ARP` | 지금 패턴 새로 쓰기 / 변주 |
| `REC` | 건반 역할: 스텝 → 연주 → 녹음 |
| `OCT-` `OCT+` | 근음 반음 이동 (연주·녹음 중에는 옥타브) |
| `SAVE` | 현재 잼 저장. 0.6초 누르면 다음 마디에 저장본 패턴으로 되돌림 |
| `HOME` | 첫 화면. 1.5초 누르면 fm1-dock 악기 목록 |
| `SELECT` 노브 | 드럼 악기 또는 커서 선택 |
| `ALGORITHM` 노브 | 새로 쓰기·변주의 복잡도 |
| `PRESETS` 노브 | 잼 1–16 (다음 마디에 바뀜) |

노브 1–4는 화면마다 다릅니다. 같은 버튼을 다시 누르면 두 번째 화면이 나옵니다.

| 버튼 | 첫 화면 | 두 번째 화면 |
|---|---|---|
| `ENV` | 컷오프, 레조넌스, 엔벨로프, 디케이 | 액센트, 드라이브, 파형, 튜닝 |
| `FX` | 드럼 필터, 드라이브, 크러시, 리버브 | 베이스 에코, 드럼 에코, 반복, 시간 |
| `LFO` | 베이스·드럼 볼륨, 악기 선택, 악기 볼륨 (흰 건반 1–7 악기, 8 베이스, 9 드럼 뮤트) | |
| `GLO` | 템포, 스윙, 근음, 16분/셋잇단 | |
| `EDIT` | 스텝의 음, 옥타브, 액센트, 슬라이드 | 길이, 회전, 복잡도, 음 이동 |

MIDI: 10번 채널은 드럼(GM 배치), 나머지는 베이스. 벨로시티 100 이상은 액센트, 겹쳐 치면 슬라이드. 외부 MIDI 클럭·시작·정지를 따라갑니다.
CC 74 컷오프, 71 레조넌스, 81 엔벨로프, 75 디케이, 16 액센트, 17 드라이브, 80 드럼 필터, 83 크러시, 91 리버브.

## 웹앱과 다른 점

- 드럼은 Super 606 킷만 있습니다. 웹앱의 첫 번째 킷(classic)은 옮기지 않았습니다.
- 리버브는 2.4초 컨볼루션 대신 메모리를 적게 쓰는 피드백 방식입니다.
- 하이햇의 배음 흔들림을 32샘플마다 갱신합니다. 음량과 대역별 세기는 원본과 1 dB 안쪽입니다.
- 확정본(P/O 키)은 `SAVE` 짧게/길게가 대신합니다.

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
