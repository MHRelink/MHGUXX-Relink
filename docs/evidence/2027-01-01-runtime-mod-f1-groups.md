# Runtime Mod F1 categories

Windows x64 UCRT64, upstream `51e4895` plus the F1 categories change. The fixture uses GU 1.4.0 and an isolated save. Anime Toon 10.1.2 and Hunter Wardrobe 3.3.2 both loaded with native ABI 17.

- `test-runtime-mod` completed 3,333 checks without failures. The fixture verifies group ordering, first-match assignment, omission of empty groups, flat legacy pages and fallback for invalid group metadata. A setting retains the same ID when grouped.
- `test-settings-panel` exercised collapsed navigation, Confirm to open, Left to close, Right to reopen, and ordinary setting controls below the group. Merely opening or closing a group leaves the settings draft clean.
- In Bherna, Anime Toon showed four top-level controls and thirteen collapsed categories. The shadow-radius slider stepped from `1.00` to `1.05`, then the built-in cartoon preset was applied inside an expanded category. Left closed the category again.
- The Wardrobe's current-outfit action stayed at the top. Expanding the quick outfit category and choosing the original appearance restored the test hunter. The game menu reported `in-game options ready=1`.
- On the already-installed Windows `1.1-preview` without grouping support, both new mod packages loaded and the Anime Toon slider still changed from `1.00` to `1.05` in the flat list.

Android and OHOS were not tested on-device. No new host exports, native ABI fields or persisted game/settings fields are required for grouping.
