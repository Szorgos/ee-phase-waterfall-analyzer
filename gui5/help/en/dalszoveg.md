---
id: dalszoveg
title: "Lyrics with your music"
lang: en
group: zene
order: 6
platforms: [linux, pi, windows, macos]
keywords: [lyrics, words, LRC, karaoke, full screen]
phrases: [how do I see the lyrics, show song words, lrc file, lyrics next to the music, sing along, lyrics do not show]
related: [most-szol-jelut, zenelejatszas]
checked: f57a8158
---

**In short:** if the lyrics are next to your music or inside the audio file, the program shows them, and if they are timed, it scrolls
them with the music.

## What is it for?
On the [Now Playing](ui:nav.cover) page you can read the words of the current track next to the cover. The line being played is
highlighted.

## When to use it
When you have the lyrics for your own music, or your files carry them in their tags. Many music download and tag editing programs
write the lyrics into the file.

## Steps
1. Start a track from the [Library](ui:view.library) page, and open the [Now Playing](ui:nav.cover) page.
2. If the track has lyrics, a [Lyrics](ui:lyrics.title) button appears under the title. Press it.
3. Click a line to hear the music from there.
4. Scroll to read ahead or back. The [Back to the current line](ui:lyrics.back) button lines the words up with the music again.
5. The [Fullscreen](ui:analog.fullscreen.enter) button fills the whole screen with the lyrics. The Esc key brings you back.

## Adding lyrics to a track
Put the lyrics file in the same folder as the audio file, and give it the same name with the .lrc ending. For example, next to “Dawn
train.flac” goes “Dawn train.lrc”. The program notices the new file the next time the track starts.

LRC is a plain text file. Each line starts with the time when it begins, in square brackets (minutes, seconds, hundredths, for
example **00:12.50**), followed by the words.

The program also shows untimed lyrics from a .txt file if its name matches the audio file. No line is highlighted then.

## Common problems
- **The button is not there.** The program found no lyrics for this track. Check that the name of the lyrics file matches the audio file
  exactly, including capital and small accented letters.
- **Accented letters are wrong.** Save the lyrics file with UTF-8 encoding.
- **The lyrics are early or late.** Add a new line at the top of the file with this in square brackets: **offset:500**. The words
  appear that many milliseconds earlier, or later with a negative number.

## Limits
- The program does not download lyrics from the internet.
- There are no lyrics for music from other programs or for internet radio, because the computer doesn't know which file is playing.
- Tracks of a SACD ISO have no lyrics. For WAV and AIFF files only a lyrics file next to them works, not the tag in the file.
- Bluetooth devices can delay the sound, so the words may run slightly ahead.
