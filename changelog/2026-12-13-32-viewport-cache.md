---
title: "GPU back end: a draw's viewport and scissor worked out once for each record"
---
- `web/gpu/backend.js`: a draw works out the viewport and scissor it sets only when the records gave new ones (`st.vp`
  and `st.sc` are new arrays at each, and a pass's size is the same for its draws); the viewport's destructuring was
  7 % of the page's samples in vkdraws. vkdraws: 430.5-433.7 frames a second, was 401.1-405.7.
