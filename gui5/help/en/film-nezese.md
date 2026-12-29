---
id: film-nezese
title: "Watching films"
lang: en
group: zene
order: 7
platforms: [linux, windows, macos]
keywords: [film, video, subtitles, audio track, picture, bookmark, repeat, timer, mini window]
phrases: [two subtitles at once, the film is too dark, black bars on the picture, quiet speech in a film, stop when I fall asleep, repeat a scene, another sound for the film, bigger subtitles]
related: [billentyuk, video-kesik, sor-es-lejatszo, kompresszor]
checked: 2c4b0b6
---

**In short:** films play on the [Now Playing](ui:nav.cover) page, and your EQ and correction work on their sound too. Everything else is behind the buttons on the picture.

## Steps
1. Open the film with the [Open](ui:video.open) button in the bottom bar, or drop it on the window.
2. Move the mouse over the picture: the buttons appear. They disappear after a few seconds.
3. Click a button and set what you like on its page. Esc closes the page.

You only see the rows that your computer and the engine can handle.

## Subtitles
- **Look:** choose one of three ready styles, or use [Custom](ui:video.st.custom) to set the font, colour, outline and background yourself.
- **[Second subtitle](ui:video.sub2):** two languages at once. Picture subtitles cannot be the second one.
- **[Read subtitles](ui:video.read):** the text of the film as a list, with search. Click a line and the film jumps there. In a long film the text loads gradually.
- **[Align by ear](ui:video.alignTitle):** if the subtitles are off, click the line you are hearing.

## Audio track
- **[Night mode](ui:video.night):** quiet speech gets louder, explosions get softer. The [Compressor](ui:mod.compressor) module does this. If the [Limiter](ui:mod.limiter) was off, the program turns it on so that the sound does not distort.
- **Separate audio file:** for example another language from another file. The X brings back the film’s own sound.
- **[Channels](ui:os.tab):** under [More settings](ui:eq.moreMenu). In a two-language film you can pick the left or the right side here.
- **[Sound late / early](ui:video.audioDelay):** only needed for a faulty film, the program makes up for its own delay by itself.

## Picture
- **[Crop black bars](ui:video.crop):** removes black edges that are part of the picture.
- **[Fine-tune picture](ui:video.fine):** brightness, contrast, saturation and gamma. The [Before / After line](ui:video.compareLine) shows the original on the left and your setting on the right, and pauses the film meanwhile.
- **[Remember for this film](ui:video.keepPicture):** without it the setting only lasts until the end of the film.

## Chapters and bookmarks
[Bookmark here](ui:video.markHere) remembers the place. Bookmarks are under the [Chapters](ui:video.chapters) button, with a picture; you can rename and delete them. A small diamond marks each one on the timeline.

## More
- **[Mini window](ui:video.mini):** the film plays in a small separate window above your other programs; bring it back with the button in place of the picture. By default the K key also turns it on and off. On some Linux desktops it can’t stay on top, and the program tells you so.
- **[Repeat a section](ui:video.loop):** the first click is the start of the section, the second is its end. You can drag the two handles on the timeline.
- **[Sleep timer](ui:video.sleep):** playback stops after the time you choose. It tells you one minute before, and one button gives you more time.
- **[Stop at the end of the film](ui:video.stopAtEnd):** the next item of the queue does not start.
- The keys are on the [Settings](ui:nav.settings) → [Keyboard shortcuts](ui:keys.title) page.

## Common problems
- **The black bar does not go away.** If the film is wider than the screen, the bar is not part of the film. In the [Aspect ratio](ui:video.aspect) row [Fill](ui:video.aspect.fill) helps, but it cuts off the edges of the picture.
- **The second subtitle is at the top.** If the first one is styled or a picture, the two would cover each other.
- **The film’s own sound is playing again.** The separate audio file was moved or deleted.

## Video on the Mac
- Video on the Mac is still experimental. It needs a separate package; music plays without it.
- If the package is missing, the [Get the package…](ui:video.pkg.get) button shows what to do. Later you find it under [Settings](ui:nav.settings) → [Player](ui:dev.tabPlayer).
- **The film does not start, and the message is about the crossover.** The active crossover does not affect the sound of the film, so the tweeter would also get the low frequencies. First connect a full-range speaker or headphones, and select them as the system output too. Only then turn off the crossover.

## Limits
- Bookmarks and remembered settings exist only on this computer. Films opened from a network address have none.
- The settings do not change the film file.
