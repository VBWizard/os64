# What `Notification` answers where notifications are blocked

`chrome159_blocked.txt` is Chrome 159.0.8154.59, headless, on Linux, with a
profile whose person has chosen "do not allow sites to send notifications"
(`profile.default_content_setting_values.notifications` is 2 in the fresh
profile's `Default/Preferences`). A row is `realm|question|answer`, for
`window` and `worker`. On a plain http address the same Chrome gives the same
rows, all of them, with no setting made.

`chrome159_detached.txt` is the same Chrome on `notification_detached.html`, a
row `question|answer`: a frame's `Notification` in its parent's hand once the
frame has gone, or as the arguments' own code removes it, and an icon whose
query is not ASCII on a page in EUC-KR.

To make either again, serve this directory from 127.0.0.1 with a server that
keeps what the page POSTs to `rows`, and open `notification_answers.html` or
`notification_detached.html` in such a profile. `notification_answers.js` is
the first one's questions.

`tools/gen_family_tables.py` reads the rows named `ctor`, `static` and
`proto`, the interface's shape, into `userland/libdom/family_tables.inc`. The
DOM host's `notification` part (`tools/test_dom_notification.inc`) runs the
same `notification_answers.js` in a window and in a worker, secure and not,
and asks the frame questions of a frame; it holds each answer to its row but
for the differences it lists by name.

The worker of the capture is made from a `blob:` address, against which no
relative address parses, so its `icon`, `badge` and `image` rows are empty
where a window's are not.
