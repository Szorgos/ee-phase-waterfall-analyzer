---
id: film-nezese
title: "Watching films"
lang: en
group: zene
order: 7
platforms: [linux, windows, macos]
keywords: [film, series, episode, season, video, subtitles, audio track, picture, bookmark, repeat, timer, mini window]
phrases: [the next episode does not start, two subtitles at once, the film is too dark, black bars on the picture, quiet speech in a film, stop when I fall asleep, repeat a scene, another sound for the film, bigger subtitles]
related: [billentyuk, video-kesik, sor-es-lejatszo, kompresszor]
checked: 049115a
---

**In short:** films play on the [Now Playing](ui:nav.cover) page, and your EQ and correction work on their sound too. Everything else is behind the buttons on the picture.

## Steps
1. Open the film with the [Open](ui:video.open) button in the bottom bar, or drop it on the window.
2. Move the mouse over the picture: the buttons appear. They disappear after a few seconds.
3. Click a button and set what you like on its page. Esc closes the page.

You only see the rows that your computer and the engine can handle.

## Watching a series
- **Click an episode:** the other films in the folder also go into the [Play queue](ui:queue.title), in order.
- **The next one starts by itself at the end** if the file names show that it continues the same series: for example S01E02, 1x02 or “Part 2”. In the last ten seconds a card in the corner of the picture shows what comes next. [Play now](ui:video.playNow) starts it at once; after [Cancel](ui:common.cancel) the program stops at the end of this episode. With separate films it always stops at the end.
- **Step at any time:** with the [Next](ui:np.next) and [Previous](ui:np.prev) buttons, or with Shift+N and Shift+P.
- **The language of the sound and the subtitles stays:** what you choose for one episode also applies to the others, if they have such a track.

## Subtitles
- **Look:** choose one of three ready styles, or use [Custom](ui:video.st.custom) to set the font, colour, outline and background yourself. The look applies to every film; styled subtitles keep their own.
- **[Second subtitle](ui:video.sub2):** two languages at once. Picture subtitles cannot be the second one.
- **[Read subtitles](ui:video.read):** the text of the film as a list, with search. Click a line and the film jumps there. In a long film the text loads gradually. If it is interrupted, start it again with the [Retry](ui:chart.retry) button. Picture subtitles have no text to read.
- **[Align by ear](ui:video.alignTitle):** if the subtitles are off, click the line you are hearing.

## Audio track
- **[Night mode](ui:video.night):** quiet speech gets louder, explosions get softer. The [Compressor](ui:mod.compressor) module does this. If the [Limiter](ui:mod.limiter) was off, the program turns it on so that the sound does not distort. It applies to every film and leaves your own compressor settings alone. If you touch the Compressor during a film, the mode turns off.
- **[Separate audio file for the film…](ui:video.audioFile):** for example another language from another file. The X brings back the film’s own sound. The program uses the same file for this film next time too. With an MP3 file the sound may come about 25 milliseconds late; if it bothers you, adjust it in the [Sound late / early](ui:video.audioDelay) row.
- **[Channels](ui:os.tab):** under [More settings](ui:eq.moreMenu). In a two-language film you can pick the left or the right side here. You can also swap the two sides or choose [Mono](ui:video.ch.mono). With multichannel sound this part is not shown.
- **[Sound late / early](ui:video.audioDelay):** only needed for a faulty film or a separate audio file, the program makes up for its own delay by itself.

## Picture
- **[Crop black bars](ui:video.crop):** removes black edges that are part of the picture.
- **[Fine-tune picture](ui:video.fine):** brightness, contrast, saturation and gamma. The [Before / After line](ui:video.compareLine) shows the original on the left and your setting on the right, and pauses the film meanwhile. You can drag the line.
- **[Remember for this film](ui:video.keepPicture):** without it the fine-tuning only lasts until the end of the film.

## Chapters and bookmarks
[Bookmark here](ui:video.markHere) remembers the place. Bookmarks are under the [Chapters](ui:video.chapters) button, with a picture; you can rename and delete them. A small diamond marks each one on the timeline.

## More
- **[Mini window](ui:video.mini):** the film plays in a small separate window above your other programs; bring it back with the button in place of the picture. On some Linux desktops it can’t stay on top, and the program tells you so.
- **[Repeat a section](ui:video.loop):** the first click is the start of the section, the second is its end. You can drag the two handles on the timeline. The third click ends it. The program does not remember it.
- **[Sleep timer](ui:video.sleep):** playback stops after the time you choose. It tells you one minute before, and one button gives you more time.
- **[Stop at the end of the film](ui:video.stopAtEnd):** the next item of the queue does not start.
- **Keys during a film:** Space: pause, ← and →: 5 seconds, F: fullscreen, K: mini window, C: subtitles, D: second subtitle, T: read subtitles, E: Before / After, N: night mode, J: bookmark, R: repeat, M: mute, S: snapshot.
- You can change them all on the [Settings](ui:nav.settings) → [Keyboard shortcuts](ui:keys.title) page.

## Common problems
- **The next episode does not start.** The order is not clear from the file names, or an episode is missing. The [Next](ui:np.next) button still works then.
- **The black bar does not go away.** If the film is wider than the screen, the bar is not part of the film. In the [Aspect ratio](ui:video.aspect) row [Fill](ui:video.aspect.fill) helps, but it cuts off the edges of the picture.
- **The second subtitle is at the top.** If the first one is styled or a picture, the two would cover each other.
- **The film’s own sound is playing again.** The separate audio file was moved or deleted.
- **On Linux, a 60 fps film is not smooth enough.** In the older X11 session a few frames may be skipped, while the sound stays in sync. It may be smoother in a Wayland session.

## Video on the Mac
- Video on the Mac is still experimental. It needs a separate package; music plays without it.
- If the package is missing, the [Get the package…](ui:video.pkg.get) button shows what to do. Later you find it under [Settings](ui:nav.settings) → [Player](ui:dev.tabPlayer).
- **The film does not start, and the message is about the crossover.** The active crossover does not affect the sound of the film, so the tweeter would also get the low frequencies. First connect a full-range speaker or headphones, and select them as the system output too. Only then turn off the crossover.

## Limits
- Bookmarks and remembered settings exist only on this computer.
- For films opened from a network address, bookmarks only last until you close the program, and settings are not remembered. Their subtitles cannot be read in full, and the program does not look for black bars.
- The settings do not change the film file.
