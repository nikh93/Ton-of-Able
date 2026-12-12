# Linked model and IR libraries

`LibraryManager` persists only absolute file links, a display name, tags, and a caller-defined JSON metadata object. It never copies, deletes, decodes, or loads media. `isMissing()` makes moved/deleted targets explicit; `relink()` validates and replaces a link while retaining its identifier and metadata.

`NamLibrary` accepts `.nam`; `IRLibrary` accepts `.wav`. Persist `toValueTree()` in the application's settings `ValueTree`. Serialization is deliberately UI-independent and can be unit-tested without audio hardware.

# Amp pictures

`AmpImageStore` keeps one record per amp (`amp/<id>` for catalog amps, `model/<file name>` for
other models) in `amp-images/index.json` beside the settings file, with the picture as a JPEG
next to it: found (file, title, creator, page) or not found. A miss stays until
`forgetNotFound()`; a picture deleted by hand counts as never looked up.

`AmpImageFetcher` works through the amps without a record on its own thread, one request after
the other with a pause in between. `lookUp` has two ways to a picture:

1. the amp's public TONE3000 page (`ampImages` or a model's `sourceUrl` in the catalogs, `source`
   of a rig): the page's preview picture. Needs no account.
2. the TONE3000 API search with the model's name (`tone3000::searchQueries` drops capture details
   and shortens step by step). Needs the app's publishable key and the user's sign-in (device
   flow, `Tone3000SignIn`); without them the amp stays open and nothing is requested.

No connection, a rate limit or a server error is not a miss: the amp is tried again at the next
start. Everything in `Tone3000.h` works on a `Transport` function, so the tests run without a
network.
