FOLIO 0.2 — a clean EPUB reader for the Kindle 4 (non-touch)
=============================================================

What it is
----------
A small native reader (one static binary) that takes over the e-ink screen
while you read and gives it back to the Kindle when you leave. It reads
.epub and .txt files from your "documents" folder.

  * Literata typeface, justified text, real hyphenation, smart quotes
  * Cover pages and illustrations (JPEG, PNG, GIF), dithered for e-ink
  * Remembers your place in every book
  * Library with a "Continue reading" card, table of contents, settings

Requirements
------------
  * Jailbroken Kindle 4 (non-touch) on firmware 4.1.x
  * KUAL installed (KUAL-KDK-1.0.azw2 in /documents)

Install
-------
1. Connect the Kindle over USB.
2. Copy the "extensions" folder from this zip to the root of the Kindle
   drive (so you end up with  Kindle/extensions/folio/folio.sh ).
   If you already have an extensions folder, just merge them.
3. Copy some .epub or .txt books into  Kindle/documents/  (sub-folders are fine).
4. Eject, open KUAL, choose  Folio > Start Folio.

Buttons
-------
  Library     Up/Down select   Left/Right or page keys: next/previous page
              Press: open book   Menu: rescan for books   Home: back to Kindle

  Reading     Page keys or D-pad Right/Down: next page
              D-pad Left/Up: previous page
              Press or Menu: settings & contents   Back: library
              Home: library (press Home again in the library to exit)

  Settings    Up/Down select   Left/Right change   Press: open/toggle
              Back or Menu: close (layout is redone when you close)

Notes
-----
  * While Folio is running the Kindle UI and USB storage are paused.
    Exit Folio (Home, or "Exit to Kindle") before plugging in USB.
  * The power button still works; the page you were reading stays on screen
    while the Kindle sleeps.
  * Settings and reading positions live in extensions/folio/state/.
    Delete that folder to reset everything.
  * Problems? Look at extensions/folio/folio.log.
  * Extra typefaces: drop  Name-Regular.ttf  (plus optional -Italic, -Bold,
    -BoldItalic) into extensions/folio/fonts/ and pick it under Typeface.

If the screen ever looks stuck
------------------------------
Hold the power button for ~20 seconds to restart the Kindle. Folio never
writes to the system partition, so a restart always brings back the stock UI.

Credits
-------
Literata (SIL Open Font License, see fonts/OFL.txt) · FBInk by NiLuJe (GPLv3)
stb_truetype (public domain) · miniz (MIT) · TeX hyphenation patterns (hyph-utf8)
