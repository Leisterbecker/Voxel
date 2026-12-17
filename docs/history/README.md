# Verlauf der Sitzungen

Ein Ordner pro Branch/Bereich (`main`, `merge`, `rendering`, `weather`, `worldgen`, `tools`, `sound`, `build`, `creatures`).
Darin liegen, wenn eine Sitzung durch eine frische ersetzt wird (`docs/COORDINATION.md`, Regel 9):

- `handoff-<datum>.md` – Übergabe: Stand, offene Punkte, Fallstricke, nächste Schritte (von Hand geschrieben).
- `chat-<datum>-<id>.md` – der ganze Chatverlauf als Markdown, erzeugt mit
  `python3 scripts/export_chat.py --area <bereich> --title "Voxel: <bereich>"`.
  Enthält alle Nachrichten und Werkzeugaufrufe (lange Ausgaben gekürzt), E-Mail-Adressen entfernt, keine
  internen Denkblöcke. Das Skript bricht ab, solange das Repo öffentlich ist.

Eine frische Sitzung liest zuerst die neueste Übergabe; der Chatverlauf dient zum Nachschlagen (gezielt mit
`grep`, nicht komplett lesen – er ist groß).
