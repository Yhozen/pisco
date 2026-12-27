---
title: "The mouse pointer of a 32-bit Windows game is drawn"
---

A browser hides its own pointer while a page has the mouse. For 64-bit Windows games the page draws one in its place.
A 32-bit game that shows Windows' pointer had none, and you could not see where you point. The page now draws an arrow
for a 32-bit game that calls SetCursor, over the game's window, until the game hides it. The arrow is the same for
every shape of cursor.

- A game that draws its own pointer may hide Windows' when Windows asks for the cursor (`WM_SETCURSOR`). It is now
  asked, so that it can.
- A game that hides the pointer with a blank cursor of its own, as SDL 2 does, has none drawn.
- A game that keeps the mouse inside a rectangle (`ClipCursor`) has it kept there.

Found with Strife. A game that gives a cursor only to its window class, or only to Direct3D 9, still has none.
