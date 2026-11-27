# Keyboard definitions

Each UTF-8 definition contains a mobile keyboard with lowercase and shifted letters and two symbol pages. `keyboard.schema.json` describes the version 1 file format. A definition can contain any number of named layouts.

| Definition | Mobile layout |
| --- | --- |
| [`en-US-qwerty.json`](en-US-qwerty.json) | US English QWERTY |
| [`es-MX-qwerty.json`](es-MX-qwerty.json) | Mexican Spanish QWERTY with ñ and an accent page |
| [`fr-FR-azerty.json`](fr-FR-azerty.json) | French AZERTY with an accent page |
| [`de-DE-qwertz.json`](de-DE-qwertz.json) | German QWERTZ with ä, ö, ü, and ß on the letter keys |
| [`el-GR-qwerty.json`](el-GR-qwerty.json) | Modern Greek with final sigma and an accent page |
| [`zh-CN-pinyin.json`](zh-CN-pinyin.json) | Mandarin Pinyin with Chinese character candidates |
| [`ar-SA-arabic.json`](ar-SA-arabic.json) | Arabic 101, RTL by default |
| [`hi-IN-inscript.json`](hi-IN-inscript.json) | Hindi InScript, including vowel signs |
| [`bn-BD-inscript.json`](bn-BD-inscript.json) | Bengali InScript, including vowel signs |
| [`id-ID-qwerty.json`](id-ID-qwerty.json) | Indonesian QWERTY |
| [`ur-PK-phonetic.json`](ur-PK-phonetic.json) | Urdu phonetic, RTL by default |
| [`ru-RU-jcuken.json`](ru-RU-jcuken.json) | Russian JCUKEN |

Arabic, Hindi, Bengali, and Russian key positions are adapted to mobile rows
from the [Unicode CLDR keyboard charts](https://www.unicode.org/cldr/cldr-aux/charts/28/keyboards/layouts/).
The RTL checkbox controls Arabic/Urdu paragraph display and typing direction;
it preserves logical Unicode text. Windows text controls use operating-system
script shaping. Native LVGL rendering limitations and font licenses are
documented in [KeyboardScriptFonts.md](../Keyboard/KeyboardScriptFonts.md).

The international profiles use familiar regional letter positions adapted to the simulator's mobile rows. [Windows keyboard layout reference](https://learn.microsoft.com/en-us/globalization/windows-keyboard-layouts)

## Keyboard Simulator

Build and run the Windows desktop simulator from the ESPOS project directory with `dotnet run --project tools/KeyboardSimulator/KeyboardSimulator.csproj`. The simulator loads the keyboard definitions beside its executable. Select an orientation, keyboard, and panel resolution in the toolbar. The `1024 × 600` panel is shown as `600 × 1024` in portrait mode. Click the on-screen keys or type into the editor above them.

Choose **Load trie…** to open an `NGTR` v2 or compact v3 file. The bar above the keys shows up to three word completions or next words based on the text before the caret. The simulator looks for a match with two previous words, then one, then unigrams as needed. Tap a suggestion to replace the current word or insert a next word. Accepting a suggestion at the end of the text adds a space.

For Mandarin, type Pinyin then choose a candidate or press Space/Enter. The
arrow buttons page candidates; Space/Enter accepts the first item on the visible
page. Pinyin does not require a trie. A loaded `zh` trie supplies contextual
next-character suggestions after committing Chinese text. Han characters form
individual context tokens, and accepting Chinese suggestions adds no ASCII
space. Arabic, Hindi, Bengali and Urdu suggestions preserve combining marks and
internal joiners used by the language model generator.

Select the keyboard that matches the trie’s generation language. The simulator uses that language’s generator normalization for suggestions and autocorrect. German keeps `ß` distinct from `ss`, Greek keeps final `ς` distinct from `σ`, and French matches both apostrophe forms to the word list’s straight apostrophe. The Spanish, French, German, and Greek profiles also normalize decomposed accents.

The simulator fills unused suggestion slots with spelling corrections drawn from the loaded trie’s unigrams. It ranks edits using the key-neighbor probabilities in Amanda Kirk’s mobile QWERTY model, with boosts from unigram counts and matching bigram or trigram context. The simulator also handles adjacent-letter swaps. The en-US layout uses the published neighbor grid, and other layouts use their configured key geometry. [Kirk thesis, Figure 3.2 and Tables 3.1–3.2](https://digitalcommons.du.edu/etd/1512/)

With a trie loaded, the simulator checks for autocorrection when you finish a word with Space, Enter, or punctuation on either the physical or on-screen keyboard. Apostrophes can be part of a word, as in `don't`. The simulator uses the same scorer as GBUTest, using the active keyboard, the loaded trie, and the last two committed words in the sentence. A replacement must outrank keeping the typed word and meet the **Autocorrect threshold**, which defaults to 0.3 and can be set from 0 to 1.

After loading a trie, choose **View trie…** to open three side-by-side lists of its retained unigrams, bigrams, and trigrams. Each list shows exact stored counts, highest first, and updates when another trie is loaded.

## Keys and geometry

Each layout contains rows in top-to-bottom order and keys in left-to-right order. The definition's `width` is the total width in relative units. Key `width` defaults to `1`, and row `offset` defaults to `0` from the left edge. Scale both using the same unit so the letter centers can be calculated consistently. For example, the second QWERTY row begins half a key to the right of the first row.

Each key has an `id`, a visible `label`, and an `action`. An optional `doubleTapAction` is used in place of the two tap actions when the host recognizes a double tap. The single and double tap gestures are mutually exclusive. Keys may use the same ID across layouts to identify corresponding positions, as the lower- and uppercase letter keys do.

Insert keys can also define an ordered `variants` array, for example
`"variants": ["À", "Á", "Â", "Ã", "Ä", "Å"]` on uppercase A. Hold the key
for one second, slide onto a highlighted variant, and release to insert it.
You can also release over the original key and then tap an option.
The base character is suppressed after a long hold. Short taps and Shift Lock
keep their existing behavior. Lists contain unique, nonempty Unicode strings;
combining sequences are supported. Omitted or empty arrays disable the popup.
Control characters and variants on system keys are rejected. The desktop
simulator and native LVGL keyboard use the same lists. Keys on the left half
open options to the right, and keys on the right half open them to the left.
Options wrap into multiple rows to fit the display; very small displays can
scroll vertically. Tapping outside dismisses the popup.

| Action | Behavior |
| --- | --- |
| `insert` | Emits `text` exactly as stored, including a space when the spacebar is pressed. |
| `switch_layout` | Sets the base layout to the named `layout` and clears Shift. |
| `shift` | Arms Shift for one insertion. If Shift is already armed or locked, turns it off. |
| `shift_lock` | Toggles persistent Shift. From one-shot Shift, this locks it. |
| `backspace` | Sends a backspace command to the host editor. |
| `enter` | Sends an enter command to the host editor. |

## Layout state

The host starts on `initialLayout` with Shift off. When Shift is armed or locked, the host displays the base layout's `shiftedLayout`. If the base layout has no shifted layout, Shift actions have no effect. A text insertion clears one-shot Shift. Shift Lock persists across insertions. Backspace and Enter leave Shift as it was.

In the mobile QWERTY profile, tap **⇧** for one uppercase insertion or double-tap **⇧** for Shift Lock. Tap the Shift key again to return to lowercase. **#@!** opens numbers and symbols, **=\<** opens the second symbol layout, **123** returns to the first symbol layout, and **ABC** returns to lowercase QWERTY.

When loading a definition, check that the initial layout, shift targets, and all switch targets exist. The initial layout and switch targets must be base layouts. A shifted layout cannot define its own shifted layout. Key IDs must be unique within each layout. The row offset plus all its key widths must fit within the definition's width. These checks depend on relationships between values and complement the JSON Schema.
