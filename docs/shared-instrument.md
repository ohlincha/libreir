# Several users on one spectrometer

## For users

- **Sign in.** *Who is measuring?* shows the last user, when, and their notes. Type part of your name in the search box, choose it and
  press **Start**. There is no password.
- **New user…** asks for a name and a group. If a similar name exists, LibreIR asks *Is this you?*, so that one person keeps one folder.
- **Folders.** Spectra go to `<data>/<user>/<date>/`.
- **Methods** hold all measurement settings, with a name and a note. Yours are in `<data>/<user>/methods/`. The lab's methods, in
  `<data>/methods/`, are listed for everyone.
- **User menu** (top right): *My folder*, *Report a problem* (a short note for the next user and the administrator), *Sign out*.
- **Automatic sign-out** comes after 15 minutes without use, with a warning 60 seconds before. It never comes during a measurement.

Users can vent and evacuate the sample compartment, not the whole bench.

## For the administrator

Choose *Admin…* on the sign-in page. The password is set at the window the first time; only a salted hash of it is kept, in `admin.json`.

The administrator can:

- vent and evacuate the bench
- read the usage log: who measured when, the vacuum at sign-out, the signal level, notes and errors. A row opens the whole log of that
  session. *Export usage log…* saves it as CSV.
- add, rename, group, merge and retire users
- read the reported problems and the trend of the *Check signal* level
- save methods for the whole lab
- set the data folder, the instrument address, the time of the automatic sign-out and the password

Files: the user list is `<data>/users.json`, the usage log `<data>/logs/usage.csv`, and the log of each session is in
`<data>/logs/sessions/`.

## Scripts and AI assistants

The same rules hold. Nothing is measured while nobody is signed in, and venting the bench needs the administrator's password
(`--admin-password` on the command line).

Someone signed in from outside, with `LibreIRCLI --remote`, can use the practice run only. To use a spectrometer, sign in at the window.
