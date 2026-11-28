TapCorrect - phone-style autocorrect for every Windows app
===========================================================
(Deutsch weiter unten)

Install
  1. Unpack the whole folder (don't start it from inside the ZIP).
  2. Right-click "Install.ps1" -> "Run with PowerShell".
     Windows asks for administrator rights - needed so the text service
     can register with Windows.
  3. Done: the icon appears next to the clock (maybe behind the ^).
     Restart apps that were already open.

  If "Run with PowerShell" closes the window right away: open PowerShell,
  go to the folder and type:
      powershell -ExecutionPolicy Bypass -File .\Install.ps1

Use
  - Right-click the icon: language, on/off, colour, excluded apps.
  - Ctrl+Shift+Q: on/off.   Ctrl+Shift+W: English/German.
  - The language is detected while you type (from the words before the
    cursor); the chosen one applies until it's clear, e.g. at the start of
    a text. English words in German sentences ("nice", "Meeting") stay.
  - Tap Ctrl on its own to take the right-hand suggestion.
  - A digit in the word closes the suggestion, like Esc.
  - Space takes the highlighted suggestion, Backspace right after undoes a
    correction. Esc closes the suggestion and keeps what you typed.
  - Teaching words: Backspace after a correction, then just keep typing.
    The second time the word is learned: from then on it is suggested, not
    corrected. Learned words: right-click the icon -> "Learned words" (a
    click forgets one).

Remove
  Right-click "Uninstall.ps1" (also in C:\Program Files\PredictiveInput)
  -> "Run with PowerShell".

Notes
  - Not code-signed yet. With Smart App Control turned on, Windows may
    block the text service; it then doesn't work on that PC.
  - Doesn't work in Store apps (e.g. the new Windows Settings search).
  - Everything you type stays on your PC. Every three hours and when the
    menu opens (at most every 15 minutes) the program asks GitHub for a
    new version; no text and no word is sent. To turn it off: right-click
    the icon -> "Check for updates". Learned words are kept in
    %LOCALAPPDATA%\PredictiveInput.
  - Free for private use; using it for work needs a licence:
    https://tapcorrect.com/business


Deutsch
-------

Installieren
  1. Den ganzen Ordner entpacken (nicht direkt aus der ZIP starten).
  2. Rechtsklick auf "Install.ps1" -> "Mit PowerShell ausfuehren".
     Windows fragt nach Administratorrechten - das ist noetig, damit sich
     der Dienst bei Windows anmelden kann.
  3. Fertig: Das Symbol erscheint neben der Uhr (eventuell hinter dem ^).
     Schon geoeffnete Apps einmal neu starten.

  Falls "Mit PowerShell ausfuehren" das Fenster sofort wieder schliesst:
  PowerShell oeffnen, in den Ordner wechseln und eingeben:
      powershell -ExecutionPolicy Bypass -File .\Install.ps1

Benutzen
  - Rechtsklick auf das Symbol: Sprache, an/aus, Farbe, Apps ausschliessen.
  - Strg+Umschalt+Q: an/aus.   Strg+Umschalt+W: Englisch/Deutsch.
  - Die Sprache wird beim Tippen automatisch erkannt (an den Woertern vor
    dem Cursor). Die gewaehlte Sprache gilt, solange noch nichts klar ist,
    z. B. am Textanfang. Englische Woerter in deutschen Saetzen ("nice",
    "Meeting") bleiben stehen.
  - Strg kurz antippen nimmt das rechte Wort im Vorschlag.
  - Eine Zahl im Wort schliesst den Vorschlag, wie Esc.
  - Leertaste uebernimmt den hervorgehobenen Vorschlag, Ruecktaste direkt
    danach macht eine Korrektur rueckgaengig. Esc schliesst den Vorschlag,
    das Getippte bleibt stehen.
  - Woerter merken: Ruecktaste nach einer Korrektur und dann einfach
    weiterschreiben. Beim zweiten Mal ist das Wort gemerkt: Ab dann wird es
    nicht mehr korrigiert, sondern auch vorgeschlagen. Gemerkte Woerter:
    Rechtsklick auf das Symbol -> "Learned words" (ein Klick vergisst eins).

Entfernen
  Rechtsklick auf "Uninstall.ps1" (liegt auch in
  C:\Program Files\PredictiveInput) -> "Mit PowerShell ausfuehren".

Hinweise
  - Noch nicht signiert. Ist auf dem PC "Intelligente App-Steuerung"
    (Smart App Control) aktiv, kann Windows den Dienst blockieren - dann
    funktioniert es dort nicht.
  - Laeuft nicht in Store-Apps (z. B. die neue Windows-Einstellungen-Suche).
  - Alles Getippte bleibt auf dem PC. Alle drei Stunden und beim Oeffnen
    des Menues (hoechstens alle 15 Minuten) fragt das Programm bei GitHub
    nach einer neuen Version, dabei wird kein Text und kein Wort gesendet.
    Abschalten: Rechtsklick auf das Symbol -> "Check for updates".
    Gemerkte Woerter liegen in %LOCALAPPDATA%\PredictiveInput.
  - Privat kostenlos; wer es beruflich nutzt, braucht eine Lizenz:
    https://tapcorrect.com/business
