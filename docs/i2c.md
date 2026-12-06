# The I2C bus

> Learning document of the OwlSight project. It explains what happens
> between the Raspberry Pi and the PCA9685 servo driver, and how the code
> (`src/hardware/i2c_device.cpp`) uses it.
> Next: [pca9685.md](pca9685.md).

---

## 1. What is I2C for?

I2C (pronounced "I-two-C" or "I-squared-C") is a **way for chips to talk to
each other**, on the same board or between nearby boards. In this project,
it is the line of communication between the Raspberry Pi and the PCA9685:

```
 ┌──────────────┐        I2C         ┌──────────┐     pulses     ┌────────┐
 │ Raspberry Pi │ ─────────────────► │ PCA9685  │ ─────────────► │ Servos │
 │  (the code)  │ "channel 0 → 1.5ms"│ (driver) │   (PWM 50 Hz)  │        │
 └──────────────┘                    └──────────┘                └────────┘
```

The Pi does **not** send the pulses to the servos itself: it sends
**instructions** to the PCA9685 over I2C, and the PCA9685 generates the
pulses, continuously, on its own.

---

## 2. Wiring: 2 shared wires

```
                 +3.3 V
                   │  │
                  ┌┴┐┌┴┐  pull-up resistors
                  └┬┘└┬┘
   SDA ────────────┴──┼──────────┬───────────────┬──────────  (data)
   SCL ───────────────┴──────┬───┼───────────┬───┼──────────  (clock)
                             │   │           │   │
                       ┌─────┴───┴──┐   ┌────┴───┴────┐
   Raspberry Pi        │  PCA9685   │   │  PCA9685 #2 │   ...
   (MASTER)            │  addr 0x40 │   │  addr 0x41  │
                       └────────────┘   └─────────────┘
                          (SLAVES)
   + one GND wire shared by everyone
```

- **SDA** (*Serial DAta*): the data bits, in both directions.
- **SCL** (*Serial CLock*): the clock, always driven by the **master** (the
  Pi). Each clock pulse means "a bit is ready, read it".
- **GND**: the common ground, the voltage reference (without it, "3.3 V"
  means nothing).

### Why the lines are "pulled" up

No chip is allowed to *push* a line to 3.3 V. The pull-up resistors keep the
lines **high by default**, and each chip can only **pull them down** (to
0 V). This is called *open-drain*.

The benefit: if two chips talk at the same time, there is never a short
circuit (none of them pushes against the other), and anyone can force a 0.
This is what makes it possible to **put several chips on the same wires**.

---

## 3. Several drivers on the same bus? Yes.

To drive more than 16 servos, a 2nd PCA9685 is connected **to the same SDA
and SCL wires** (in parallel, as in the diagram above). PCA9685 boards often
have connectors on both sides to chain them.

The only condition: **each chip must have a different address.**

---

## 4. The address, in practice

### What is it?

An I2C address is a **7-bit number** (0 to 127) unique to each chip on the
bus. Everyone hears every message (they share the same wires), but each
message **starts with the address of its recipient**. Each chip compares
this number with its own:

- it matches → it listens and answers;
- it does not → it ignores the rest of the message.

Analogy: an apartment building corridor where the mail carrier shouts
"apartment 40!": everyone hears it, only number 40 opens the door.

### Where does the PCA9685's address come from?

Part of it is **burned into the chip**, part of it is **chosen by wiring**
with 6 pins, A0 to A5 (on the boards, they are small solder bridges):

```
 bit:       6    5    4    3    2    1    0
          ┌────┬────┬────┬────┬────┬────┬────┐
          │ 1  │ A5 │ A4 │ A3 │ A2 │ A1 │ A0 │
          └────┴────┴────┴────┴────┴────┴────┘
            ↑    └──────── pins: 0 = tied to GND (default), 1 = tied to VCC
          set by the manufacturer

 All bridges open : 1 000000 = 0x40   ← this project's board
 A0 bridge soldered: 1 000001 = 0x41   ← a 2nd driver
 A1 bridge soldered: 1 000010 = 0x42   ← a 3rd
 ...
```

So up to 62 PCA9685 can share one bus (some addresses are reserved), which
means nearly 1000 servos.

The **0x70** address visible in `i2cdetect` is the "*All Call*" address:
**every** PCA9685 on the bus answers it at the same time (to command them
all at once). It is not used here, and the code disables it.

### On the wire, the address is followed by a "direction" bit

The first byte of a message = **7 address bits + 1 bit that says whether the
master wants to write (0) or read (1)**:

```
          address 0x40 (7 bits)    R/W
          ┌───────────────────────┬───┐
 write:   │ 1  0  0  0  0  0  0   │ 0 │ = 0x80
 read:    │ 1  0  0  0  0  0  0   │ 1 │ = 0x81
          └───────────────────────┴───┘
```

The code never handles this bit: it gives `0x40`, and the Linux kernel adds
the direction bit depending on whether `write()` or `read()` is called.

---

## 5. What travels on the wires: bits, START, STOP, ACK

### One bit

The master toggles SCL. While SCL is **high**, SDA must stay stable: that is
when the bit is read. SDA only changes while SCL is **low**.

```
 SCL  ‾‾\__/‾‾\__/‾‾\__/‾‾\__/‾‾
 SDA  ___/‾‾‾‾‾‾\_____/‾‾‾‾‾‾‾‾‾
          1     1   0    1          (read during each SCL "bump")
```

### START and STOP

Two special cases, which deliberately "break" the rule above (SDA changes
*while* SCL is high): this is what makes them recognizable.

```
              START                        STOP
 SCL  ‾‾‾‾‾‾‾‾‾‾‾‾‾\____ ...      ____/‾‾‾‾‾‾‾‾‾‾‾‾
 SDA  ‾‾‾‾‾‾‾\__________ ...      _________/‾‾‾‾‾‾‾
             ↑                             ↑
   SDA falls, SCL high            SDA rises, SCL high
   "attention, message!"          "end of message"
```

At rest, both lines are high (thanks to the pull-ups).

### ACK: not a byte, just 1 bit

Each byte (8 bits) is followed by a **9th clock pulse** reserved for the
answer. During this 9th pulse, the master releases SDA, and **whoever just
received the byte** pulls SDA low:

```
 clock pulse    :  1   2   3   4   5   6   7   8 │ 9
 SDA            :  b7  b6  b5  b4  b3  b2  b1  b0 │ 0 = ACK  ("received")
                   ←──── sent by the sender ────→ │ 1 = NACK (nobody answered,
                                                  │           or "stop, enough")
```

- When the **Pi writes**, the **PCA9685 sends the ACK**.
- When the **Pi reads**, the **Pi sends the ACK** (and a NACK on the last
  byte to say "I'm done").

If an address with no chip behind it is called, nobody pulls SDA: the line
stays high = NACK. The kernel detects it, `write()` fails, and the code
throws an exception. This is also how `i2cdetect` finds the chips: it tries
every address and notes the ones that answer ACK.

---

## 6. Messages are not always 3 bytes long

The length depends on what is sent. The PCA9685's rule (and that of most
register-based chips):

> **After the address, the 1st byte received = the number of the target register.**
> **The following bytes = the values to write, starting at that register.**

### Writing 1 register: 3 bytes

`writeRegister(0xFE, 121)`: setting the frequency divider:

```
 START │ 0x80        │ACK│ 0xFE              │ACK│ 0x79 (121)   │ACK│ STOP
       │ 0x40+write  │   │ register number   │   │ value        │   │
       │             │   │ (PRE_SCALE)       │   │              │   │
```

### Writing 4 registers at once: 6 bytes

`setPulseWidth(0, 1558.3)`: a 1558 µs pulse on channel 0 (how the values are
computed is explained in [pca9685.md](pca9685.md)):

```
 START │ 0x80 │ACK│ 0x06 │ACK│ 0x00 │ACK│ 0x00 │ACK│ 0x3F │ACK│ 0x01 │ACK│ STOP
       │addr+W│   │ reg  │   │ON_L  │   │ON_H  │   │OFF_L │   │OFF_H │   │
```

Thanks to **auto-increment** (a PCA9685 option that the code enables), the
chip automatically moves to the next register after each byte received:

```
 bytes received:  [0x06]  [0x00]  [0x00]  [0x3F]  [0x01]
                    │        ↓       ↓       ↓       ↓
                    │      0x06    0x07    0x08    0x09   ← registers written
                    └─ starting point
```

### What the code does, and what Linux does

```
 The code:      write(fd, [0x06, 0x00, 0x00, 0x3F, 0x01], 5)
                          ← it only provides the register number and the data
                    │
 Linux kernel:      ▼  adds START, the address byte (0x40 + write),
                       checks each ACK, adds STOP
                    │
 The Pi's I2C       ▼  toggles SDA and SCL electrically
 controller:
```

This is why, in `writeRegisters`, the buffer sent is simply:

```
 buffer = [ startReg | value 0 | value 1 | ... ]
```

### Duration of a message

By default the Pi runs the bus at **100 kHz** (100,000 clock pulses per
second). One byte = 9 pulses (8 bits + ACK). The 6-byte message above:
6 × 9 + START/STOP ≈ 56 pulses ≈ **0.56 ms**. Negligible next to the ~25 ms
of face detection.

---

## 7. Reading a register: send the number, without a value

To read, the code **writes only the register number** (no value), then does
a **read**, during which the chip sends back the stored byte.

`readRegister(0x00)`: reading MODE1:

```
 1) write: START │ 0x80 (addr+W) │ACK│ 0x00 (register no.) │ACK│ STOP
                       "I'm interested in register 0x00"

 2) read : START │ 0x81 (addr+R) │ACK│ 0x21 ◄── sent by the PCA9685 │NACK│ STOP
                                          value of MODE1       the Pi: "I'm done"
```

In the code, it is literally a one-byte `write()` followed by a one-byte
`read()`.

> Detail: the standard allows chaining both without a STOP in between (a
> "repeated START"). The PCA9685 accepts both ways; the simplest one is
> used.

---

## 8. On the Linux side: `/dev/i2c-1`, `open` and `ioctl`

On Linux, the Pi's I2C bus no. 1 (pins GPIO2/GPIO3) is represented by a
special file, `/dev/i2c-1`. It is not a real file on disk: it is a **door to
the kernel's I2C driver**.

```cpp
fd = open("/dev/i2c-1", O_RDWR);   // 1. open the bus → we get a number (fd)
ioctl(fd, I2C_SLAVE, 0x40);        // 2. "the next read/write calls on this fd
                                   //     are for slave 0x40"
write(fd, ...);                    // 3. messages to 0x40
read(fd, ...);
close(fd);                         // 4. close (done by the destructor)
```

`ioctl` (*input/output control*) is a catch-all system call used to send
**configuration commands** to a device: here, choosing the slave.

### And with several drivers?

Two ways to do it:

**(a) A single `fd`, changing the address every time**:
```cpp
ioctl(fd, I2C_SLAVE, 0x40);  write(fd, ...);   // driver 1
ioctl(fd, I2C_SLAVE, 0x41);  write(fd, ...);   // driver 2
ioctl(fd, I2C_SLAVE, 0x40);  write(fd, ...);   // driver 1 again
```
It works, but it is easy to forget an `ioctl` and write to the wrong driver.

**(b) One `fd` per driver**: this is what this project does:
```cpp
Pca9685 driver1("/dev/i2c-1", 0x40);   // its own I2cDevice → its own fd
Pca9685 driver2("/dev/i2c-1", 0x41);   // another fd, set once to 0x41
```
Each `I2cDevice` object opens the bus **for itself** and does its `ioctl`
**only once**, in its constructor. After that, the recipient cannot be
mixed up: `driver2` always talks to 0x41. Both `fd`s share the same physical
bus; the kernel makes sure the messages are not mixed.

---

## 9. Summary

| Question | Answer |
|---|---|
| What does I2C connect? | The Pi (master) and one or more chips (slaves), through SDA + SCL + GND |
| Several drivers? | Yes, on the same wires, each with a different address (A0–A5 bridges) |
| The address? | A 7-bit number at the start of each message; only the matching chip answers |
| Message size? | Variable: address + register number + as many data bytes as needed |
| ACK? | 1 bit (9th clock pulse): the receiver pulls SDA to 0 to say "received" |
| Reading? | Write the register number alone, then read: the chip sends the value back |
| Who handles START/STOP/ACK? | The Linux kernel; the code only provides the useful bytes |
