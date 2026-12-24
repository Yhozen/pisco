---
title: "Making the page builder's bundle asks again when a download is refused"
---
`tools/builder-bundle.sh` fetches the licences of what it carries, and gave up at the first refusal. GitHub refused one with
429 (too many requests) twice in one day, and each time a pull request's tests failed at `pagebuild`. It now asks up to
seven times more, waiting longer each time, about two minutes in all.
