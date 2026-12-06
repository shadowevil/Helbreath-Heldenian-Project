# decisions: Hotkeys and dialog transparency

*Sidecar of `../decisions.md` (top index, scope rule and entry format live there; the Contents block below lists every entry). Split out of `ui-look.md` on 2026-12-06 (d-026 size limit).*

## Contents (one line per entry; "Before ..." is WHEN to read it)

- d-176 F11 toggles dialog transparency as in 3.82 (screenshot on Print Screen); every in-game dialog frame follows it at one alpha; no new hotkeys. Before changing hotkeys or dialog transparency.
- d-178 While typing in chat every hotkey and all world input is blocked; only the text input's keys and the open dialogs' input work. Before changing which keys work while typing.

## d-176 F11 transparency, Print Screen screenshot, every dialog translucent

- Date: 2026-12-06.
- Quote: "2.20 and 3.82 should be F11 if I am not mistaken?" and "We want to avoid creating new hotkeys" (on dialog transparency; the 3.82 client toggles m_bDialogTrans on VK_F11, with Ctrl+W as a copy, and takes screenshots on VK_SNAPSHOT). Then "Print Screen, as in 3.82 (Recommended)" (where screenshots go) and "All the same, as in 3.82 (Recommended)" (text-heavy dialogs get the same transparency).
- Decided: F11 toggles dialog transparency again (Ctrl+W stays); screenshots move back to Print Screen, and if the input library cannot see Print Screen on a platform that is reported to the user before anything else is chosen. Every in-game dialog frame follows the setting at one alpha (0.25, as 3.82), read once in the shared frame helpers; text stays opaque; front-end notices (connecting, login messages) stay opaque. No new hotkeys are invented; key changes restore 3.82 behaviour.
- Recorded in: HH-0680.

## d-178 While typing in chat, only chat input works

- Date: 2026-12-06.
- Quotes: "Match 3.82" (asked whether keys that still fire while typing in chat, such as F1, F2-F11, Ctrl+M, Ctrl+0-9, Home, Tab, Insert and Delete, should match 3.82's typing guards or stay as they were), then, the same day: "Chat should block all input except for general chat input" and "Well all input except the dialog inputs".
- Decided: while a chat or other text input is active, every hotkey and all world input is blocked. What still works: the text input's own keys (typed text, editing and cursor keys, copy and paste, Enter to send, Esc to cancel, the whisper-history arrows) and the open dialogs' own input. The later quotes go further than 3.82 and settle it.
- Recorded in: HH-0681.
