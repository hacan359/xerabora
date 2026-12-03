# xeRAbora for Android

The whole xeRAbora client on an Android phone. You need no PC: the
console finds the phone on your Wi-Fi, and you get each achievement as
a notification.

## Install

1. Download `xerabora-android.apk` from the
   [latest release](https://github.com/hacan359/xerabora/releases/latest)
   and install it. You need Android 8.0 or later. The first time,
   Android asks you to allow installs from the browser.
2. Open the app. Allow notifications and running without battery
   optimization when it asks. Without them the app stops when the
   screen turns off in the middle of a game.
3. On the **SETTINGS** tab, sign in with your RetroAchievements login
   and password and paste the Web API key, as on a PC.
4. Put the phone on the same Wi-Fi as the console. On the PS2, select a
   game, press △ and choose **RA: check game support**. Then start the
   game.

## Using it

- You get one notification with the game you play, your achievements,
  points and play time, and a separate one for each new achievement.
- **Quit** in the notification or **QUIT** on the page closes the app.
- The Back button opens a menu: **Minimize** keeps the app running,
  **Quit** closes it, **Send log** shares the log for a bug report,
  **About and licenses** lists the credits.
- The page opens in your phone's language: English, Portuguese, Spanish
  or Russian. Change it in the header.

## Updates

When you open the app, it checks for a newer release and offers
**Install**. The first time, Android asks you to allow installs from
xeRAbora. You stay signed in.

## If the console does not find the phone

- Check that the phone and the console are on the same Wi-Fi.
- Keep the phone's screen on while you run the check and while the game
  starts. Some phones do not hear the console with the screen off.
- Close the client on your PC. Run one client on the network.

More in [Before you report a problem](../docs/TROUBLESHOOTING.md).

## For developers

How the app is built and signed: [DEVELOPMENT.md](DEVELOPMENT.md).

## Credits

Android app by MrRexD ([oMrRexD](https://github.com/oMrRexD)). It is part of xeRAbora and shares its
MIT license (`client/LICENSE`); the app shows it, with the licenses of rcheevos and of the page's
libraries, under **About and licenses**.
