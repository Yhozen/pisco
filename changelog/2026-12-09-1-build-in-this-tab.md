---
title: Build it in this tab, an experiment
---
The store can build an app in the browser tab, with nothing installed: drop your file, press "Build it here", and
keep the tab open. The app is then kept in this browser and played from there. It is offered for the apps the
builder in the page can build, once the site publishes that builder.

- **Where it starts:** "Build it in this tab (experiment)" when `/check` knows your file, and "Try building it in
  this tab (experiment)" on the app's page. Where PISCO answers from your computer, the store does not offer it:
  PISCO builds it there. It is not offered on phones.
- **Before it starts** the page says what it takes: the compiler fetched once and kept by the browser, 1 to 2 GB of
  memory, about how many minutes (an estimate, from the build on a computer), the tab open; the app is kept in this
  browser only, and your file is not sent anywhere.
- **Stop, or a reload:** what was done is kept, and building again starts from there. One build at a time, in all
  the tabs of a browser.
- **Your library** on the web lists what was built in this browser, with Play and Remove, and the space it takes.
- Measured in headless Chrome on a 4-core machine, with hello32: from the file dropped on `/check` to Play in 59 to
  62 s, then its 7 checks passed in the player.
