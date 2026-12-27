wide.print.book - portable (64-bit Windows)
===========================================

No install and no build: everything needed is in this folder.

Run:                    double-click wide.print.book.exe
Open a book at start:   wide.print.book.exe --book "C:\path\to\book.epub"
Command line (CLI):     wide.print.book.cli.exe --help

Keep all files and folders together: the Qt runtime (Qt6*.dll and the plugin
folders) and wide.print.book.cli.exe are loaded from this folder.

Settings are saved per Windows user; nothing is written to this folder unless
you choose to save something there.

Sample book: samples\sample-book.epub
License: MIT, see LICENSE.txt