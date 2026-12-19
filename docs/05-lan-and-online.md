# LAN and Online play

The port's network play is the game's own i.LINK play, carried over UDP between PCs. The lobby, the choice of riders, the
start of a race and the syncing of the riders during it are the game's code, unchanged. Only the layer below, the one that
moved small packets between PlayStation 2 consoles, is new (`runtime/net.cpp`, about 500 lines).

## Why i.LINK and not the game's LAN or Online

The game has three network modes, kept in one number (`[[0x404818] + 0x2e4] + 0x60`):

| Mode | Menu row (original) | What is underneath |
|---|---|---|
| 0 | i.LINK: Host, i.LINK: Join | Sony's ILSOCK library: datagrams to every console on the cable |
| 1 | LAN | Sony's MGCL / DME libraries over the network adaptor (libnet), a network configuration file on the memory card |
| 2 | Online | The same, and Sony's Medius servers, which were shut down |

Modes 1 and 2 need the network adaptor's start-up, a saved network configuration, and for Online a server that no longer
exists. Mode 0 needs nothing but "send these bytes to everyone" and "what has arrived": eleven small functions. So all four
network rows of the port's Multiplayer page run mode 0.

## The eleven functions

All are in the game's program at 0x1cbe10 to 0x1cc7c0 and are replaced whole (their names are in `info/functions.tsv`).

| Address | Name here | What it did on a PlayStation 2 | What it does now |
|---|---|---|---|
| 0x1cbe10 | IlInit | loads the driver, starts the library | opens the session (see below) |
| 0x1cc230 | IlExit | stops it | closes the session |
| 0x1cc190 | IlBusStatus | asks how many consoles are on the cable | delivers what has arrived, sets the number of PCs |
| 0x1cc280 | IlOpen | makes a socket | gives a number |
| 0x1cc300, 0x1cc370, 0x1cc400 | IlClose, IlBind, IlConnect | | nothing: there is one channel |
| 0x1cc490, 0x1cc590 | IlSend, IlSendAsync | sends up to 250 bytes with an 8-byte header {length, consoles} | sends the same over UDP |
| 0x1cc6c0 | IlRecv | waits for a datagram | never called (see "the reading thread") |
| 0x1cc7c0 | IlEui | this console's 8-byte number | a random number made at the first use |

The game's packets: 44 bytes in the menus (they start with 0xbeadface; the byte after says what the packet is about), 116
bytes during a race.

Two things that cost time:

- **The 8-byte number must not look negative.** The game keeps -1 in the free places of its list of players and treats any
  number whose upper or lower half is negative as "nobody". With such a number for the host, a joined PC says "The host has
  left the game" the moment the riders are to be chosen. Both halves are kept positive.
- **The reading thread.** The game starts a thread that waits in IlRecv and puts each datagram into a ring of 16 (at
  0x4abae0), or, during a race, hands it to a function (pointer at 0x4acaf8). The runtime runs the game on one thread and does
  not run that one. Its work is done by `pump` in net.cpp, on the game's thread, each time the game asks the bus's state or
  reads the ring (0x304710).

## The connection

One PC hosts: it opens UDP port 28372 (another one with the environment variable `ATV_NETPORT`). The others send only to
the host, and the host passes on to everyone else what each one sends. So the others never need an open port, and a session
over the internet needs one forwarded port, at the host.

Every UDP packet starts with `AT2N` and one byte:

| Byte | Meaning |
|---|---|
| 1 DATA | a datagram of the game follows (header and packet) |
| 2 HELLO | "I am in your session", sent to the host each second; the host takes the sender in (up to three besides itself) |
| 3 BYE | leaving |
| 4 WELCOME | the host's answer to HELLO and SEEK |
| 5 SEEK | "who hosts?", sent to every network the PC is on; answered, and nothing more |

**LAN: Join** sends SEEK each second (to 255.255.255.255, to each network adapter's own broadcast address and to this PC
itself) and joins the first host that answers. SEEK does not take a place in the session: one PC asks from several
addresses at once, and the host must not count it several times.

**Online: Join** asks for the host's address in a small Windows box (`window_ask_address` in window.cpp; the last address
is kept in atv.cfg as `netjoin=`) and sends HELLO there.

A thread of its own receives, passes on and sends HELLO, also while the game is loading a track and asks nothing for
seconds. A PC is taken for gone after 30 seconds of silence, the time the game itself waits.

## The menu

`menus.cpp` changes the Multiplayer page (its texts are in the disc's `PAGE03.RES`):

| Row | Was | Is | Does |
|---|---|---|---|
| 1 | Split Screen | Split Screen | unchanged |
| 2 | i.LINK: Host | LAN: Host | the game's own row |
| 3 | i.LINK: Join | LAN: Join | the game's own row |
| 4 | LAN | Online: Host | run as row 2 |
| 5 | Online | Online: Join | asks the address, then run as row 3 |

Three things about the game's i.LINK play are different here, because on a PlayStation 2 a reset was needed after it:

- The game starts the library once and never stops it. The session is therefore opened each time a row is chosen
  (`net_set_role`) and closed when the Multiplayer page is on the screen again (`net_leave`).
- After i.LINK play the game switches its LAN and Online rows off. They are switched on again each time the page opens.
- A PC that has joined takes no button on the page after it ("Under Host Control"), also while no host was found; only the
  game's 30 seconds without a host end that. The back button is made to leave there (`LobbyInput`).

## Testing on one PC

`scripts/nettest.ps1` starts hidden copies of the test program, one hosting and up to three joining, each with its own
scripted buttons, and makes a contact sheet of each one's screen. Switches read by the program:

| Variable | Meaning |
|---|---|
| `ATV_NETROLE` | `host`, `join:<address>` or `join:` (look for a host): every network row does this, and no box is shown |
| `ATV_NETPORT` | the host's UDP port |
| `ATV_NETLOG` | a log line for each kind of packet, each page and each alert |
| `ATV_NETLAG`, `ATV_NETLOSS` | hold back what arrives by so many milliseconds; drop so many percent of it |

Seen working this way: the lobby following the host, the choice of riders, a race with four PCs in which each one sees the
others drive, a race with 80 ms delay and 5 % loss, leaving and hosting or joining again, single player after a session,
a PC that vanishes in the middle of a race (the others race on and read "Check Network Connection.").

Not yet tried: two real PCs, a real internet connection, Freestyle and the other event types.
