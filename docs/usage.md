[← HOARD](../README.md)

# Using HOARD

Point at a picture and its buttons show: **♥** like (again: unlike),
**✕** hide (with **Undo** in the status bar for a few seconds), **⤓** save
to the library, **⧉** copy in full size - a suggestion's original is
fetched first. The keys do the same for the picture under the mouse: `L`,
`X`, `S`, `Ctrl+C`; `Ctrl+Z` undoes. A click anywhere else on the picture
shows similar ones. The right-click menu also copies the post's link or the
file's path, opens either, and can leave a picture's folder out of the
library.

## Pages

The board shows 50 pictures a page, moved through as in B.LAIR_QT: under it
**◀ Previous**, the page box, **Next ▶** (also `Ctrl+PgUp` / `Ctrl+PgDn`),
and **Load more**, which puts the next page under the ones on the board.
**Endless scrolling**, next to them, makes it one long board that loads the
next 50 as you near its end, the cards already there staying where they
are. **Autoscroll** moves the board by itself at the speed chosen beside
it, loads the next page at the end and stops at the last. While either of
the two is on, the page buttons are off. At the end of the suggestions
**Find more** looks for new ones. Saving or copying
leaves the board as it is - a saved picture stays in its place, marked
"yours" - until **Refresh** (`F5`) or another view works it out again.

## The CLIP add-on

**The CLIP add-on** (☰ → CLIP add-on) is optional: HOARD learns taste from
tags alone - on pictures that have tags, as well as CLIP does (held-out AUC
0.85 against 0.84). The add-on adds what tags cannot: "more like this" by
how pictures look rather than by their tags, search by description, tags
for pictures from folders (which have none), and the same picture found on
two sites. It needs PyTorch (`python-pytorch`, optional in the package) and
downloads CLIP's weights (338 MB) after saying what they are and whose.

## Describing a picture

**Describe a picture** (`Ctrl+F`, with the add-on) finds the pictures that fit a description
among the library and the suggestions: CLIP's text half turns the words
into the same kind of vector as the pictures. It understands English best
("a girl reading in the rain"). At the end of the results **Look on the
sites** goes further: the tags HOARD knows that are closest to the
description (by the same text half: "a knight in armour" gives knight,
armor) are searched on the chosen sites, and what comes back is ranked by
the description too. The first search asks to download CLIP's
tokenizer vocabulary (1.3 MB, MIT, checked against git's checksum of it
at a fixed commit); the text half's weights are in the model file already.

## Tags

**Tags** (right-click → Tags) are the picture's own - or, for a picture from
a folder, tags guessed from its closest tagged pictures - and the tags
related to them. A click shows every picture with that tag, and **Look on
the sites** searches for it.

## Blacklist

**The blacklist** (☰ → Blacklist) is B.LAIR_QT's - every site's tags and
each site's own, shown as they are and changed in B.LAIR_QT - plus HOARD's
own tags. Both keep pictures out when HOARD looks for them and off the
board, on every site.

## Everything else

Under ☰: [the library and the sites](library-and-sites.md), the theme - the system's,
B.LAIR_QT's own, or one of B.LAIR_QT's twenty - and the language: English,
Polish, German, Danish, Russian, Simplified Chinese or Japanese, as the
system, as B.LAIR_QT, or chosen -
it changes at once, in a new window where the old one was.

The status bar says how good the taste model is: how often it tells a kept
picture from one not kept among pictures it did not learn from (5-fold
cross-validation, the area under the ROC curve) - not on the ones it was
trained on, where every model looks better than it is.
