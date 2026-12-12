# ESFloppy
An ESP32-based floppy drive and hard disk emulator for the Lisa, Mac, Apple ][, and Apple ///. It can even emulate Twiggy drives!

<img src="images/esfloppy_standalone_picture.png" width="800" />
<img src="images/esfloppy_lisafpga_picture.png" width="800" />

Sorry about the rolling shutter on the OLED display in the LisaFPGA picture; I spent about 30 minutes trying to get rid of it and this was the best I could do...

# Introduction
One of my key goals with the [LisaFPGA project](https://github.com/alexthecat123/LisaFPGA) was to provide a fully-integrated Lisa solution that included both hard disk and floppy disk emulation on the PCB. ProFile hard disk emulation was easy since I could just stick an ESP32-S3 on there and throw a slightly-modified version of my [ESProFile](https://github.com/alexthecat123/ESProFile) code onto it, but floppy emulation was a whole different matter. Floppy Emu is really the only good option out there, but obviously it's a standalone product that I can't stick on my board, so I had to come up with something of my own, and ESFloppy is the result of that. It started out as an ESP32-S3 on the LisaFPGA board that could emulate Sony 400K/800K and Twiggy drives, but now it also comes in a standalone version that can emulate just about everything the Floppy Emu can!

## Features
Here are all of the current features of the ESFloppy emulator:
- Images do NOT have to be contiguous on the SD card, so no "file is not contiguous" errors to worry about!
- Dual Twiggy drive emulation for the Lisa 1; this is the only emulator capable of this as far as I'm aware.
- 400K and 800K Sony 3.5" disk emulation, compatible with both Lisa and Mac.
- Automatic encapsulation of .sit, .hqx, and .bin archive files into an HFS/MFS image in 400K/800K mode, allowing you to directly "mount" archives on a Mac.
- Emulation of up to 4 Hard Disk 20 drives on compatible Mac models. Can mount Apple Partition Map images in this mode, allowing BlueSCSI and ISO CD-ROM images to be used directly.
- Single and Dual Disk ][ emulation for all Apple ][ models (dual drive emulation works on all models except the IIc); can emulate both 13-sector AND 16-sector disks.
- Disk /// emulation of up to 3 daisy-chained drives for us few Apple /// owners out there. This isn't just Disk ][ emulation with a different connector; it actually implements the Disk ///'s extra features.
- Supports WOZ images in the Disk ][ and /// modes, and is compatible with every copy-protection scheme that I've been able to test.
- Emulation of up to 4 UniDisk 3.5" drives on compatible Apple ][ models.
- Emulation of up to 4 SmartPort hard drives on compatible Apple ][ models.
- Reading, writing, and formatting of disks are all supported on all image types.
- Supports a wide variety of image types; basically everything you can think of except .moof.
- Multiple adapter boards that allow connection to different types of connectors on different computers.
- Very small/cheap BOM with the ESP32 being the only IC; no extra CPLD or other support chips needed.
- Several cats in the UI!

## Limitations
It's also worth listing some of ESFloppy's limitations relative to its closest competitor, Floppy Emu, so that you can make an informed decision about which one is best for you. If it's not on this list, then you should be able to safely assume that ESFloppy can do it just as well as (and in some cases better than) the Floppy Emu.
- As of right now, ESFloppy can only emulate 400K and 800K 3.5" drives; there's no 1.44MB support. I might be adding 1.44MB support in the future though.
- Raw .moof flux images aren't supported in Sony 400K/800K mode. Very few 400K/800K disks are distributed in this format anyway, and any that are can be easily found in other formats too, so I doubt anyone will be upset about this.
- I didn't bother implementing a couple of Floppy Emu's weirder modes that very few people probably ever use, like the SmartPort Unit 2 mode that does some weird trickery to let you boot from Unit #2 on the SmartPort interface.

# Buying/Building One
If you just want to buy an off-the-shelf ESFloppy, they're for sale through [MacEffects](https://maceffects.com/products/esfloppy-floppy-disk-drive-emulator-for-apple-lisa-apple-ii-apple-iii-and-macintosh). Depending on what computer you're planning on connecting it to, you might also need one of the ESFloppy Adapter boards, which are all linked in the main ESFloppy product listing. For more info on the adapter boards and when each one is necessary, check out the [Connecting to a Computer](#connecting-to-a-computer) section down below.

## Building One Yourself

If you instead want to build one yourself, I'll walk you through the process. It's not as hard as you might think because JLCPCB will not only manufacture the PCBs for you, but they'll also assemble them, so it's a pretty hands-off process on your end. I guess you could use some other PCB manufacturer too, but I'd highly recommend JLC because the bill of materials is tailored to the parts that they have in stock, and their prices also tend to be the cheapest.

### Ordering Boards

Start by going to [the JLCPCB site](https://jlcpcb.com/) and clicking Order Now. Then click the "Add gerber file" button and upload the Gerber files for the ESFloppy PCB, which you can find in the ```hardware/ESFloppy_PCB/vX.X/``` directory, where ```vX.X``` is the revision of the PCB. Obviously I'd suggest choosing whatever the latest revision is. If you want to fabricate one of the adapter boards instead of the main PCB (see the [Connecting to a Computer](#connecting-to-a-computer) section to determine when they're needed), upload the files for the corresponding adapter from the other subdirectories in the ```hardware/``` directory.

Once your files are uploaded, the site should look like this:

<img src="images/jlc_upload_gerbers.png" width="800" />

There are only two settings that you may want to change here, both of which are optional. First is the PCB Quantity, which has to be 5 at a minimum, but you can increase it from there if you want to get some boards for friends. And second is the PCB Color; I really like black, but it's completely up to you.

Once you've got those settings configured to your liking, scroll down to the bottom of the page and turn on the switch next to PCB Assembly. You'll probably want to leave all of the settings at their defaults, although you can decrease PCBA Qty if you want them to assemble fewer PCBs than the number that they're actually manufacturing for you. Any PCBs that you elect not to have them assemble will just be shipped to you bare. The screen should now look like this:

<img src="images/jlc_enable_assembly.png" width="800" />

Now go ahead and hit Next, and you'll be presented with this preview of the front and back of the board. I have no clue what the purpose of this is given that the previous screen showed a preview too, but it's here for whatever reason. Just hit Next again.

<img src="images/jlc_pointless_preview.png" width="800" />

Now it'll ask you to upload a BOM (bill of materials) and CPL (pick-and-place) file for assembly. Both of these can be found in the same directory as the Gerbers that we uploaded earlier. So go ahead and upload the files that it wants, and then hit Process BOM & CPL.

<img src="images/jlc_upload_bom.png" width="800" />

Once it finishes processing the files, you'll be presented with a screen that lists out all of the parts that will be used on the board. Make sure that all parts have their checkmarks checked, and that none of them report an inventory shortage. If any of them do have an inventory shortage, click the part and use the Search Part function to find an alternative with the same specs and footprint.

Two of the adapter boards are a bit weird and are going to contain parts that we intentionally don't want to place, so for those, you'll want to make sure that one of the checkboxes is NOT checked.
- For the DB19 Adapter that uses a real DB19 connector as opposed to a makeshift pin header connector, you'll want to uncheck the box next to J2 (the DB19 connector) since they aren't manufactured anymore and you'll need to install it yourself when you receive the boards.
- For the DB19 Adapter that uses the makeshift pin header connector, uncheck the box next to J1 (the 20-pin IDC connector). Unless you pay an absurd amount of extra money, JLC will only assemble one side of your board for you, but this board has components on both sides, so we need to unselect one side's worth of components so there's only one side for them to assemble. This means that you'll need to solder in a 20-pin IDC connector when you receive the board.

Once you're content that the parts selection looks good, hit Next again.

<img src="images/jlc_verify_bom.png" width="800" />

Now you'll see a nice little rendering of the board that shows how all of the parts will be placed. Give it a quick look to make sure everything looks reasonable-ish, and then hit Next yet again.

<img src="images/jlc_3d_rendering.png" width="800" />

Last step: you'll now see a screen breaking down the full cost of the PCB fabrication and assembly, with a dropdown box on the right that lets you select a product description that presumably gets sent to customs. Pick something arbitrary here (I don't think it really matters) and then hit Save to Cart.

<img src="images/jlc_save_to_cart.png" width="800" />

Now you should be clear to check out and you'll hopefully have your boards within two weeks!

### Final Assembly

Once the boards are ordered, there are a couple of other things you'll need to get up and running.

- A [microSD card](https://www.amazon.com/dp/B0BF5XMJCM/). Any size is fine; you probably already have one of these lying around and don't even need to order one. But if you're having any trouble for whatever reason, the 64GB PNY cards I've linked here are tested and known to work very well.
- An [SH1106 128x64 1.3" I2C OLED display](https://www.amazon.com/dp/B0C3L7N917). I don't think I need to explain what this is for. Be sure you get an SH1106 display as opposed to something like an SSD1306, and make sure it's I2C (4-pin) not SPI (6-pin). Some manufacturers put GND as pin 1 and VCC as pin 2, whereas others reverse them and put VCC on pin 1 and GND on pin 2. You want the kind that puts GND on pin 1. If you order the one from the link I provided, then you don't need to worry about any of that.
- Some [20-pin IDC cables](https://www.amazon.com/dp/B0FVRPS9LW/) for connecting ESFloppy to your host computers. The exact quantity will vary depending on which adapter boards you're using, and you may not need any at all if the computer already has a cable in it; I'd suggest ordering the 5-pack that I linked above just to be safe.
- A [26-pin IDC cable](https://www.amazon.com/dp/B07G251GD6/) if you have the Apple /// Adapter and are planning on using ESFloppy with the external floppy port of an Apple ///. Note that the external port of an Apple ///+ is a DB25 not an IDC-26, so you'll have to build your own additional adapter that plugs into the the IDC-26 on the Apple /// Adapter if you have one of those. You can use [this diagram](https://www.apple3.org/Documents/Technotes/TA29457.html) to figure out how to wire up such an adapter. If you're going to connect ESFloppy to the Apple ///'s (or ///+'s) internal port, there's probably already a cable inside the machine that you can use.
- A male DB19 connector if you ordered the "real DB19" version of the DB19 Adapter board. This is the thing I was talking about earlier that JLC can't assemble for you and that you'll need to solder on yourself. I can't give you a link to one of these because they're not made anymore; search eBay and make sure you look for edge-mount ones, not through-hole ones.
- A [male 20-pin IDC connector](https://www.digikey.com/en/products/detail/sullins-connector-solutions/SBH11-PBPC-D10-ST-BK/1990065) if you ordered the "pin header DB19" version of the DB19 Adapter board. This is the other thing that I mentioned JLC couldn't assemble earlier since it's on the rear of the board and JLC charges a ton of extra money to do double-sided assembly.

For reference, here's what the proper type of DB19 connector should look like for the "real DB19" adapter board:

<img src="images/db19_front.png" width="800" /> <img src="images/db19_back.png" width="800" />

And here's how you install the 20-pin IDC on the back of the "pin header DB19" version of the DB19 Adapter board. Notice that it's on the opposite side of the board from the pin header DB19 connector.

<img src="images/crappy_db19_adapter_soldering.png" width="800" />

Plug the OLED into the ```CONNECT OLED HERE!``` header on the main ESFloppy PCB. Make sure it's properly aligned with the connector, without being shifted to the left/right by a pin or two.

<img src="images/oled_connection.png" width="800" />

For instructions on how to connect/use the adapter board (if you ordered any), go read the [Connecting to a Computer](#connecting-to-a-computer) section. But before you even think about doing that, you probably want to get some firmware on the board...

# Installing/Upgrading the Firmware
There are three different ways to do this, and which one you choose comes down to whether you have a LisaFPGA or standalone ESFloppy and whether your ESFloppy has ever been programmed before.

## Option 1 - Update Directly From the SD Card
This method is the easiest of the three and works with both standalone and LisaFPGA ESFloppies, but they must have already been programmed in the past.

Download the [build/esfloppy_fw.bin](build/esfloppy_fw.bin) firmware file from this repo and copy it to the root of your microSD card. Insert the card into your ESFloppy and turn it on. You'll see a progress bar as the firmware upgrade commences. Once it's done, ESFloppy will tell you that the update succeeded and prompt you to press SEL to reboot. At this point you can delete the file from the card if you want, but you don't have to.

If the firmware version on the SD card is older than or the same as the one that's already installed, then the upgrade will be skipped entirely, which is why you don't need to delete the file from the card after the upgrade completes. But if you want to force the "upgrade" to happen anyway, you can hold down the PREV and NEXT buttons (LEFT and RIGHT on Rev. 3 LisaFPGA boards) simultaneously while resetting ESFloppy. This causes the version number check to get skipped and you can "upgrade" to a version that's not newer than the one that's currently installed.

The firmware update mechanism that I'm using is incredibly robust and it should be virtually impossible to corrupt the firmware in the event of a botched update (you can even pull the SD card out mid-update and it'll just revert to the old firmware version), but if the update somehow does corrupt your firmware, you'll need to try Option 3 (or Option 2 if you have a LisaFPGA) to bring things back to life.

<img src="images/17_fw_progress.png" width="400" /> <img src="images/18_fw_success.png" width="400" />

## Option 2 - Program With the LisaFPGA Programming Script
This option is pretty straightforward, but only works on the LisaFPGA version of ESFloppy. If you have a standalone model, then this isn't for you.

Just clone the LisaFPGA repo and run the [program_board.sh](https://github.com/alexthecat123/LisaFPGA#programmingupdating-the-firmware) script. This will automatically grab the latest ESFloppy firmware, build it, and install it onto your board, and also upgrade the ESProFile firmware and FPGA bitstream at the same time if applicable. Literally just one command!

## Option 3 - Compile the Firmware From Source
This is definitely the hardest and most annoying method, but it's what you have to do if neither of the above methods fit your situation. LisaFPGA users shouldn't ever need to do this, but if you've built a standalone ESFloppy instead of ordering a preprogrammed one, then you'll need to do this to get the initial firmware on it.

Start by downloading the Arduino IDE from [here](https://www.arduino.cc/en/software/) and install it onto your computer if you don't already have it.

Once you have it installed, download this repo and open the file [ESFloppy/ESFloppy.ino](ESFloppy/ESFloppy.ino) in the IDE. This will not only open that file, but will also automatically open all of the other source files at the same time. The IDE should now look about like this:

<img src="images/arduino_ide_open.png" width="800" />

Now we need to install the ESP32 board package to add support for the ESP32-S3 and also a few libraries that we need to get the SD card and OLED running. Let's start with the board package. Click the icon on the left vertical bar that looks like a circuit board (the one right below the folder icon) and then type "esp32" in the Filter your search... box. Find the board package called "esp32 by Espressif Systems" (the second one in my photo) and hit Install. Do NOT choose the Arduino ESP32 Boards option; that's not the one we want.

<img src="images/esp32_board_package_install.png" width="400" />

And now onto the libraries. There are two that we need: SdFat and u8g2. Click the bookshelf icon that's right below the circuit board on the left vertical bar and search for "sdfat". Install the "SdFat by Bill Greiman" library. Then search for "u8g2" and install the one that says "U8g2 by oliver". And that's it; all of our dependencies are now satisfied!

<img src="images/sdfat_install.png" width="400" /> <img src="images/u8g2_install.png" width="400" />

Once all that's done, plug your ESFloppy (or LisaFPGA board) into your computer over USB and go to Tools->Board and select ESP32-S3 Dev Module as your board. Then go to Tools->Port and select whichever USB port your ESFloppy is connected to as your port. If you're not sure which port to pick, press and hold the RESET button on your ESFloppy. Whichever port disappears from the list is the one you want to choose. And last but not least, go to Tools->USB CDC On Boot and make sure it's Enabled.

They should already match, but take a look at all of the other settings in your Tools menu and make sure they match what you see in my screenshot here. One big thing is that if your partition scheme isn't the same as mine (Default 4MB with spiffs), SD card-based firmware updates won't work when you go to update using [Option 1](#option-1---update-directly-from-the-sd-card) in the future, so make sure not to mess that up!

<img src="images/tools_menu_config.png" width="400" />

Once all that's done, hit the right-arrow icon in the top-left of the screen to compile and upload the code to your board. Wait for that to finish, and then rejoice in the knowledge that you should never have to do this again since you've now unlocked the ability to update using [Option 1](#option-1---update-directly-from-the-sd-card). How nice.

### Making a Firmware Update File
If you're modifying the code and building from source, you can easily create an esfloppy_fw.bin file to make use of the SD card firmware update feature. To create this file, make sure you've installed the ESP32 board package and libraries as described above, ensure that arduino-cli and Python 3 are installed and on your path, and then run ```./esp32Package.sh``` from the root of this repo. This is a bash script, so you'll need macOS or Linux to run it (or I guess WSL if you're still using Windows for some inexplicable reason). This will generate your firmware update file in [build/esfloppy_fw.bin](build/esfloppy_fw.bin).

# Using It
Now let's talk about how to actually do something "productive" (as productive as anything floppy disk-related can be) with one of these things!

## Connecting to a Computer
Although the ESFloppy board itself only has a 20-pin IDC connector on it, it can connect to a variety of different connectors on the Apple ][, Apple ///, Mac, and Lisa thanks to a set of adapter boards that I've designed for it.

Note that ESFloppy is powered over the floppy connector by the host computer itself, so you don't need to have a USB cable connected while using it. Connecting a USB cable doesn't hurt anything, but it's not necessary.

I would advise against connecting ESFloppy to or disconnecting ESFloppy from your host computer while the computer is turned on to prevent damage to either device, but I've definitely done it quite a few times myself without any issues. Just don't hold me responsible if you try it and something blows up!

With that out of the way, let's talk about how to get connected to each compatible host machine and when the adapter boards are appropriate.

### Attaching to the External Floppy Connector
Certain computers have an external floppy connector that you can plug ESFloppy into without having to disassemble the machine at all. How nice!

#### DB19 Connection
Attaching ESFloppy to the external DB19 floppy port on any machine requires that the DB19 Adapter board be connected to your ESFloppy. This is easy; just take a 20-pin IDC cable and connect it between the floppy connector on your ESFloppy and the TO ESFLOPPY connector on the DB19 Adapter. Then plug the DB19 Adapter into the DB19 floppy port on the back of whatever computer you're trying to attach it to.

Using the DB19 Adapter, you can connect ESFloppy to the external floppy port on the following computers:
- Pretty much all Macintosh models.
- The Apple IIc and IIc+.
- The Apple IIgs.

There's a catch with the IIc though. If you're emulating the Disk ][, the internal floppy drive is always designated as Drive 1, so your external drive will be Drive 2. And the Apple ][ is incapable of booting from Drive 2, so you're stuck not being able to boot from the external connector. The solution is either to connect to the internal connector instead (see below), or use UniDisk 3.5" or SmartPort HD mode. Both UniDisk 3.5" and SmartPort HD mode will happily boot from the external connector on a IIc as long as you have any ROM version other than 255; this external port boot limitation only exists with the Disk ][.

The IIc+ doesn't have this same problem because it uses a 3.5" internal drive instead of a 5.25" drive, so the external drives are actually considered to be Drives 1 and 2 as far as the 5.25" drives are concerned. What this means is that you can boot from an external Disk ][ attached to the DB19 connector on the IIc+, which is pretty neat!

Just like the IIc+, the Apple IIgs routes both Drives 1 and 2 out over the DB19 connector, so you can start your ESFloppy up in Dual Disk ][ mode and emulate both drives at once while only being connected over this single connector!

I've designed two different versions of this adapter: one that uses a real DB19 connector, and another that uses a "custom" DB19 connector made of 19 male header pins aligned in the right pattern on the PCB. The reason for the two different versions is because real DB19s are unobtanium in modern times, so unless you're lucky enough to have a stash of them somewhere, you're kind of out of luck. Back in 2016, Steve Chamberlain from BMOW started a group buy and [paid an absurd amount of money](https://www.bigmessowires.com/2016/06/04/db-19-resurrecting-an-obsolete-connector/) to get a brand new batch of them manufactured for Floppy Emu, but something tells me he wouldn't be willing to sell me any given the nature of this project...

<img src="images/good_db19_adapter_connection.png" width="800" /> <img src="images/crappy_db19_adapter_connection.png" width="800" />

#### External Apple /// Connection
There's one other computer that you can attach to externally that requires a different type of adapter, and that's the Apple ///. This one uses the very aptly named Apple /// Adapter, which is also really easy to hook up. Just like with the DB19 Adapter, run a 20-pin IDC cable between the floppy port on your ESFloppy and the TO ESFLOPPY port on the adapter. And then connect a 26-pin IDC cable between the TO APPLE /// port on the adapter and the external disk connector on the rear of your Apple ///. Take a look at this picture to make sure you did it right.

One nice thing about the Apple ///'s disk interface design is that it supports daisy-chaining up to 3 drives on the same connector, so attaching this single cable allows you to emulate three whole external drives at once!

But unfortunately, just like with the IIc, external drives on the Apple /// are NOT bootable. You have to connect as an internal drive (keep reading) in order to be able to boot.

<img src="images/external_disk_iii_connection.png" width="800" />

Note that the ///+ uses a DB25 (that has to have pin 13 removed or else it can apparently damage the machine) for its external floppy port instead of an IDC-26. Obviously the Apple /// Adapter isn't compatible with this, so you'll have to build your own additional adapter that plugs into the the IDC-26 on the Apple /// Adapter if you have one of those. You can use [this diagram](https://www.apple3.org/Documents/Technotes/TA29457.html) to figure out how to wire up such an adapter. I didn't design one because of how rare the ///+ is; there will be practically zero people who want to try and emulate external drives on one.

### Attaching to the Internal Floppy Connector
If the external connector doesn't meet your needs (or your computer doesn't have one), then you'll probably want to attach ESFloppy to one of your machine's internal floppy connectors. This of course requires opening up your machine in order to expose the connector. Let's go over how this works.

#### Direct 20-Pin IDC Connection
In a lot of cases, you won't even need an adapter here; a 20-pin IDC between the internal connector and ESFloppy is all you need! Those cases are:
- Sony 400K/800K emulation in the Lisa.
- All Macintosh models.
- Single-drive Disk ][ emulation in all Apple ][ models except the IIc+.

Connecting to the Macintosh and Lisa should be pretty easy, but there's a bit of nuance to go into with the Apple ][. A Disk ][ controller card will have two 20-pin headers on it: one for Drive 1 and one for Drive 2. You can connect directly to either one, keeping in mind that you'll only be capable of emulating the drive whose number you're connecting to. So in the vast majority of cases, you'll want to pick Drive 1 since it's the only one that's bootable. It is NOT possible to do dual Disk ][ emulation while only being plugged into one of the connectors; we'll talk about how to do that in a second. On the Apple IIc, there's only one header on the motherboard for the single internal drive, so you don't need to worry about picking a connector or anything like that.

And one additional warning about the Apple ][. The headers on the Disk ][ controller card aren't keyed, so it's very possible to accidentally plug your cable into the header backwards or off by a pin. This connector carries 12V, so doing this will very likely fry your ESFloppy and possibly your Apple ][ as well. Double-check that your connector is plugged in the right way around and isn't skewed off to the side or anything. The red stripe on your IDC cable should be aligned with the side of the header that has 1 and 2 written next to it, as shown in this photo:

<img src="images/single_disk_ii_connection.png" width="800" />

The IIc+ uses a 3.5" internal 800K drive, and I haven't tested ESFloppy's Sony emulation on it since I don't have a IIc+, so you can't currently connect ESFloppy to the internal 20-pin connector of the IIc+. You'll instead want to attach to the IIc+ using the [DB19 Connection](#db19-connection) option.

#### Dual Disk ][ Connection
If you have a IIgs or IIc+, you'll want to use the [DB19 Connection](#db19-connection) option up above; both of these machines route both drives out over the DB19 connector. Otherwise, for all other Apple ][ models, keep reading.

For dual Disk ][ emulation, you'll need the Disk ][ Adapter. Start by connecting a 20-pin IDC between your ESFloppy and the TO ESFLOPPY port on the adapter, and then run two more 20-pin IDCs from the DISK ][ CARD DRIVE 1 and DISK ][ CARD DRIVE 2 ports on the adapter to the Drive 1 and Drive 2 connectors on your Disk ][ interface card. As I mentioned above, make sure you connect the cables to the interface card the right way around!

<img src="images/dual_disk_ii_adapter_connection.png" width="800" />

#### Twiggy Connection
Attaching ESFloppy to the Twiggy connectors inside a Lisa 1 (or Lisa 2/5 with the appropriate I/O board ROM) requires the Twiggy Adapter. Connect a 20-pin IDC cable between your ESFloppy board and the TO ESFLOPPY port on the adapter, and then connect the two Twiggy cables inside the Lisa's drive cage to the UPPER TWIGGY and LOWER TWIGGY connectors on the adapter. If you're not sure which one is the upper Twiggy and which one is the lower Twiggy, just guess; getting them backwards won't hurt anything and you'll quickly be able to see if you guessed right or not once you insert a disk and see which drive the Lisa detects it in. If you're attaching ESFloppy to a 2/5, the Twiggy cable that previously went to the Lite Adapter is the lower drive.

Unfortunately, Twiggy cables are NOT keyed, so there's nothing stopping you from plugging the cables in backwards and completely frying both your ESFloppy and Lisa. There's not a ton I can do about this other than warn you about it here. So when attaching the Twiggy cables, make sure that they're plugged in the right way around. The easy way to do this is to make sure that the side of the Twiggy connector coming from the Lisa with the two little grooves in it is facing up towards the notch in the receptable on the Twiggy Adapter board. Interestingly enough, at least in my Lisas, this ends up meaning that the red stripe on the Twiggy cable is NOT pin 1, so the stripe shouldn't align with the dot on the Twiggy Adapter. Double-check this connection to be sure you don't break anything!

<img src="images/twiggy_adapter_connection.png" width="800" />

#### Internal Apple /// Connection
To connect to the internal floppy port in the Apple ///, you'll need an Apple /// Adapter. Connect a 20-pin IDC cable between the floppy port on your ESFloppy and the TO ESFLOPPY port on the adapter. And then connect a 26-pin IDC cable between the TO APPLE /// port on the adapter and the internal disk connector on the motherboard of your Apple ///.

Unlike external Apple /// drives, the internal drive IS bootable, so you'll be able to boot from your ESFloppy if you connect to the internal connector like this!

<img src="images/internal_disk_iii_connection.png" width="800" />

## Preparing an SD Card
First and foremost, make sure you're using a good-quality SD card. If you're not, then you might experience some weirdness from time to time (read/write operations failing, data corruption, and so on). I like [these 64GB PNY cards](https://www.amazon.com/dp/B0BF5XMJCM), but as long as it's good quality from a good brand, you should be fine.

Format your card as FAT32. Note that Windows won't format cards over 32GB as FAT32 by default, so you'll need to use a third party tool such as [GUIFormat](https://guiformat.net/download/) to achieve this on a large SD card. macOS and Linux will be more than happy to format large cards as FAT32, so this is yet another cue for Windows users to finally switch away from that dumpster fire of an OS. Once your card is formatted, copy all of your disk image files over to it. Feel free to organize them into subdirectories if you'd like; that's all fully navigable in the file picker. Here's a table showing what disk image formats ESFloppy supports in each emulation mode.

| Emulation Mode | Supported Image Types |
| -------------- | --------------------- |
| Twiggy | .dsk, .img, .image, .dc42 |
| Sony 400K/800K (Both Mac and Lisa) | .dsk, .img, .image, .dc42, .sit, .hqx, .bin |
| Hard Disk 20 | .dsk, .hda, .iso, .cdr, .toast |
| Single and Dual Disk ][ | .dsk, .do, .po, .d13, .2mg, .2img, .nib, .woz |
| Internal and External Disk /// | .dsk, .do, .po, .2mg, .2img, .nib, .woz |
| SmartPort HD | .dsk, .hdv, .do, .po, .2mg, .2img |
| UniDisk 3.5" | .dsk, .do, .po, .2mg, .2img |


Obviously, make sure you insert the SD card into the SD card slot on your ESFloppy board (or the ESFLOPPY SD slot on your LisaFPGA board) before trying to use the emulator. This paragraph shouldn't need to exist, but someone got mad at me over their LisaFPGA board not working because they somehow didn't realize that you had to turn the power switch on, so perhaps it needs to be said after all.

Anyway...

## The UI
If you've ever used a Floppy Emu before, then you should be right at home here. I made a lot of tweaks that make ESFloppy's interface (in my opinion) more visually appealing, easier to use, and more cat-heavy, but the general idea is quite similar overall.

NOTE: On Rev. 3 and earlier versions of the LisaFPGA board, the NEXT button is labeled RIGHT and the PREV button is labeled LEFT, but that naming was really stupid and confusing, so it's been updated to NEXT/PREV on the standalone board and subsequent LisaFPGA revisions.

### The Startup Screen
When ESFloppy first turns on, or you press the RESET button, you'll see one of two things. If you don't have an SD card inserted, your card is defective/flaky, or it's not FAT32-formatted, you'll see an "SD card error" screen like one of these.

<img src="images/01_sd_init_failed.png" width="400" /> <img src="images/02_sd_root_failed.png" width="400" />

But if your card is inserted and working properly, then you'll start by seeing a picture of a cat that I drew in LisaDraw. If you've watched the Adrian's Digital Basement series where I helped him repair a Lisa, [you might recognize it](https://youtu.be/Pyjc61kXSdI?list=PL4tFqFVNf5LQ-OE8JGNMJQoVOmgkyTorC&t=3168). This image is just a testament to my incredible artistic talent; maybe I should've been an artist instead of a computer engineer...

<img src="images/20_cat_splash.png" width="400" />

But unfortunately my lovely cat drawing can't stay with us forever. Once the cat goes away, you'll see a variant of this screen:

<img src="images/05_welcome_twiggy.png" width="400" />

Notice that this screen displays the emulator's current emulation mode in text as well as in a graphic. If you wait for a few seconds, this screen will disappear and you'll be led to the emulator status screen, but you also have the option to press SEL to enter another menu. If you do that, you'll end up on...

### The Settings Screen
The Settings screen does exactly what it says: it allows you to configure some settings related to the functionality of your ESFloppy. These settings are stored in non-volatile memory, so they persist across power cycles, resets, and firmware upgrades. The Settings screen looks like this:

<img src="images/06_settings.png" width="400" />

You can navigate through the menu options with the NEXT/PREV buttons, using the SEL button to pick one.

The options available in this menu are:

#### Emulation Mode...
This one opens a whole submenu and lets you pick which emulation mode you want to be in. It looks like this:

<img src="images/07_emulation_mode.png" width="400" />

Note that if you're using an ESFloppy that's built into a LisaFPGA board, you'll only see the Twiggy and Lisa 400K/800K options since none of the others apply to the Lisa.

The modes should be pretty self-explanatory, but I'll explain them anyway just in case.

| Emulation Mode | Explanation |
| -------------- | ----------- |
| Twiggy | Emulates dual Twiggy drives for the Lisa 1. |
| Lisa 400K/800K | Emulates a single Sony 400K/800K 3.5" drive for the Lisa. |
| Mac 400K/800K | Emulates a single Sony 400K/800K 3.5" drive for the Mac. |
| Hard Disk 20 | Emulates up to 4 Hard Disk 20s on compatible Mac models. |
| Single Disk ][ | Emulates a single Disk ][ drive for any Apple ][ model. |
| Dual Disk ][ | Emulates dual Disk ][ drives for any Apple ][ model except the IIc. |
| Internal Disk /// | Emulates the single internal Disk /// drive in an Apple ///. |
| External Disk /// | Emulates up to 3 external Disk /// drives in an Apple ///. |
| SmartPort HD | Emulates up to 4 SmartPort hard disks on compatible Apple ][ models. |
| UniDisk 3.5" | Emulates up to 4 SmartPort-based UniDisk 3.5" floppy drives on compatible Apple ][ models. |

Note that there are two 400K/800K modes: one for Lisa and one for Mac. Make sure to pick the right one for your system! It won't hurt anything if you pick the wrong one, but it also won't work. Read the [Technical Details](#technical-details) section for an explanation on why if you're curious.

#### Contrast
Adjusts the contrast (brightness) of the display in increments of 8, with a minimum of 8 and a max of 255. Pressing SEL while on this item highlights it for editing, and then you can use NEXT/PREV to increase/decrease the value. When you're done, press SEL again to finish editing.

#### Screen Dim
Toggles the screen auto-dim feature on and off. If enabled, this feature will dim the display to 1/8 of the contrast setting after 30 seconds of inactivity to reduce OLED burn-in.

#### Save and Reboot
Commits any changes to these settings to non-volatile storage and reboots ESFloppy.

#### Discard and Reboot
Reboots ESFloppy, discarding any changes you may have made to the settings.

#### About...
Displays some info about ESFloppy and its current firmware version. Press SEL to return to the main settings menu.

#### My Cat...
Click it and see for yourself. I'm certainly not going to spoil it here!

### The Status Screen
If you let the startup screen go by without pressing SEL to enter the settings screen, you'll be sent to the status screen, which is the main display that you'll see while using ESFloppy.

It looks like this in the Sony 3.5" emulation modes:

<img src="images/09_status_sony_empty.png" width="400" />

Like this in the dual Twiggy emulation mode:

<img src="images/11_status_twiggy_empty.png" width="400" />

And like this in Hard Disk 20 mode:

<img src="images/21_status_hd20_empty.png" width="400" />

The other modes are pretty similar, just with different icons and info text of course.

Notice that it looks quite bare because you don't have a disk inserted. Let's change that by inserting a disk! In the single-disk emulation modes (Sony, single Disk ][, Internal Disk ///), you can just hit SEL to bring up the file picker for the single drive. In the multi-disk modes (everything else), notice that one of the drive icons is highlighted white. This is the drive that's currently selected for interaction. Use the NEXT/PREV buttons to move the highlight to whatever drive you want to insert a disk into, and then hit SEL to bring up the file picker.

Go read the [File Picker](#the-file-picker) section below to learn how to use it if you don't know already, and then come back here once you have your disk(s) inserted.

Okay, so now you should have one or more disks inserted into your drives and the status screen should look something like this in Sony mode:

<img src="images/10_status_sony_loaded.png" width="400" />

This in Twiggy mode (assuming disks inserted into both drives):

<img src="images/12_status_twiggy_loaded.png" width="400" />

Or this in Hard Disk 20 mode (disks inserted in drives 1 and 2, but drives 3 and 4 empty):

<img src="images/22_status_hd20_two_drives.png" width="400" />

And so on for the other modes; once again, they're all pretty similar.

In all emulation modes, you get to see the image name, the current status of the disk (Idle, Read, or Write), and what block (Hard Disk 20, SmartPort HD, and UniDisk 3.5" modes) or track/side (all other modes) was most recently accessed. Certain modes have more space to spare on the screen, and will display more fun info, like your disk image type for instance.

Notice the little "lock" icon next to the drive number badge for the .iso image in HD20 mode. Since ISO images are assumed to be CD-ROMs, they're mounted as read-only, and the lock indicates this. You might also see the lock icon next to a WOZ image in the Disk II and Disk /// modes since WOZes have a flag in their metadata that can be set to mark them as read-only.

In all of the emulation modes, you can highlight one of the drives and press and hold SEL for half a second to eject the disk that is currently inserted. Use this with caution; make sure that the host computer is done accessing the disk before you eject, especially in the case of the hard drive emulation modes. Twiggy mode has an extra quirk here too; read about it [down below](#twiggy) before you try to use a Twiggy disk.

### Mode-Specific Info
Here's some more detailed information about each of the emulation modes and how it works. If you're looking for instructions on how to physically connect ESFloppy to your computer before using any of these modes, go read the [Connecting to a Computer](#connecting-to-a-computer) section for that.

#### Disk Memory
Before talking about the actual modes, I'd like to note a neat feature that several of the modes have: they remember which disks you had inserted last time ESFloppy was turned on and automatically reinsert those disks on the next power-up. Modes where the user will likely want disks to persist across power cycles or would want a disk to be immediately inserted at boot have this feature, while others don't.

Here are all the modes that remember disks across power cycles:
- Hard Disk 20
- Single Disk ][
- Dual Disk ][
- Internal Disk ///
- External Disk ///
- SmartPort HD
- UniDisk 3.5"

And here are the ones that don't:
- Twiggy
- Lisa 400K/800K
- Mac 400K/800K

The disk memory information is stored in a config file on the SD card called ```ESFloppy.cfg```; open the file and read the comments at the top if you're curious about how it works. You should never have to edit this file by hand.

#### Twiggy
<img src="images/24_status_twiggy_mode.png" width="400" />

Twiggy mode emulates a set of two Twiggy floppy drives, the insanely-rare drives that were used in the Lisa 1. This mode would probably work with the incredibly rare prototype Apple /// Twiggy controller card too, but that hasn't been tested.

This mode supports both raw and DC42 images, but realistically speaking all Twiggy images are going to be in DC42 (.dc42 and sometimes .image) format; I don't think I've ever seen a raw one. This is because the DC42 format is the only format that supports the 12 extra tag bytes that are present in each Twiggy sector, and they're required by the Lisa.

Keep in mind that the Twiggy has a pretty impressive software eject mechanism that differs from how all the other emulation modes work. A real Twiggy drive has a button on it that you press to eject the disk, but this doesn't directly command an eject; it sends an eject request to the OS, which then finishes any work that it was doing with the disk and ejects it once it's done. You can request an eject by highlighting your desired drive and pressing (NOT pressing and holding) SEL. Then wait for the OS to finish up and eject the disk; it could take tens of seconds depending on what the Lisa is doing. What you should NEVER do (unless the Lisa is hung and you have no other choice) is to press and hold SEL for half a second or more, which force-ejects the disk, essentially ripping it out of the drive.

#### Lisa 400K/800K and Mac 400K/800K
<img src="images/25_status_lisa_mode.png" width="400" />

The Lisa and Mac 400K/800K modes are so similar that it's worth just combining them into one entry here. Both modes emulate a single Sony 400K/800K 3.5" floppy drive. Mac mode won't work when connected to a Lisa and vice versa, although it also won't damage anything.

You should always use Lisa mode when ESFloppy is connected to a Lisa, even if you're running Mac OS on your Lisa through MacWorks. The different Lisa and Mac modes come down to quirks of how the floppy controller hardware differs between the machines, not the OSes themselves.

As with Twiggy mode, both raw (.dsk, .img, .image) and DC42 (.dc42, sometimes .image) images are supported.

StuffIt, BinHex, and MacBinary (.sit, .hqx, and .bin) archives are also supported; you can select one as if it's a disk image (as long as it's 803,328 bytes or less) and ESFloppy will build a read-only HFS or MFS container disk around it on the fly, with the file type and creator information set properly for the archive's type. This allows you to easily transfer software from archives into Mac OS (MacWorks in the case of the Lisa) without having to manually build disk images around your archives. If the archive is 399,360 bytes or less, ESFloppy will encapsulate it inside a 400K MFS-formatted image, whereas if it's more than 399,360 but still within the 803,328 byte bound, ESFloppy will use 800K HFS instead. If you're on a Mac 128K or 512K, you're going to be limited to archives of 399,360 bytes or less; these models are incapable of reading HFS or 800K disks. Obviously this feature is only useful in Mac OS and MacWorks; other Lisa-specific OSes aren't going to care very much.

Given that disk ejection for Sony 400K/800K drives is software-controlled, you should avoid pressing and holding SEL to command a force eject if you can help it. This is the equivalent of sticking a paperclip into the little eject hole on a real 400K/800K drive and should only be used if the Mac/Lisa froze or is powered off. For normal disk ejection, command the eject in software like you would with a real disk and wait for the emulator to eject it before inserting a new one.

##### Lisa-Specific Notes
LOS doesn't support 800K disks unless you've installed the [EXC 800K driver](https://www.macintoshrepository.org/23882-lisa-office-system-800k-driver). Without this driver, accessing 800K disks will fail. Even with the driver, formats will often fail; this is a problem I've noticed on ESFloppy, Floppy Emu, and real drives, so it's not just an issue with ESFloppy in particular. Most of the other Lisa environments (such as MacWorks, Xenix, and UniPlus) support 800K without any issues.

Raw images will only work in MacWorks, not in any other Lisa environment, because all of the other Lisa OSes require each floppy disk sector to have an extra 12 tag bytes that only the DC42 format can represent. If you try to use a raw image in any other Lisa OS, you'll probably get some weird errors...

#### Hard Disk 20
<img src="images/23_status_hd20_mode.png" width="400" />

Hard Disk 20 mode allows you to emulate up to 4 simultaneous Hard Disk 20 external hard drives for your Mac. Note that the Hard Disk 20 is only compatible with the following Mac models, and many of them don't support all 4 drives.

Keep in mind that most of this list was assembled based on claims I found online and I haven't tested with many of these models myself, so your mileage may vary.

| Mac Model | Max Number of Drives |
| --------- | -------------------- |
| 512K - Note: Requires loading HD20 support from floppy; not built into ROM. | 4 |
| 512Ke | 4 |
| Plus | 4 - Tested and confirmed! |
| SE | 2 |
| Classic | 2 |
| Classic II | 2 |
| IIci | 2 |
| Portable | 2 |
| IIsi | 2 |
| LC | 2 |

HD20 mode supports raw or Apple Partition Map-formatted disk images in .dsk, .hda, .iso, .cdr, and .toast format. Apple Partition Map support means that you can pick a BlueSCSI hard disk image or a CD-ROM image and ESFloppy will automatically find and mount the HFS partition in the volume. If there are multiple HFS partitions in the Apple Partition Map volume, it'll just pick the first one. Given that .iso, .cdr, and .toast extensions imply a CD-ROM, images with these extensions will be mounted as read-only, while all other images will be mounted as read-write. To indicate an image being read-only, you'll see a little "lock" icon appear next to the drive number badge, as seen next to Drive 2 in the screenshot above.

Notice that despite the Hard Disk 20 name, you are NOT limited to only emulating 20MB hard drives. You can make your disk images whatever size you want (within the 2GB HFS limit) and ESFloppy will report the appropriate size to Mac OS and allow you to make use of the full disk space.

The Hard Disk 20 is NOT hot-pluggable, so if you insert a new image after your Mac has already turned on, the system won't see it until the next boot. This is just the nature of the Hard Disk 20's DCD protocol and not a limitation of ESFloppy itself. So just go ahead and reboot, and your disk should show up just as you expect.

Because of how DCD daisy chaining works, you must fill the hard disk slots starting at slot 1 and working up to slot 4. You can't have any gaps in your list, like having slots 1 and 3 filled with slot 2 empty. ESFloppy enforces these requirements for you, so you shouldn't ever have to worry about manually ensuring this.

Be careful not to eject your hard disk images while your Mac is actively using them. Hard drives obviously aren't designed to be ejected while the computer is on, so use extreme caution to avoid data corruption. I'd suggest only ejecting an image when you're on the "It's now safe to turn off your Macintosh" screen whenever possible.

#### Single Disk ][
<img src="images/27_status_single_disk2.png" width="400" />

Single Disk ][ mode emulates one single Disk ][ floppy drive, and is compatible with all Apple ][ models.

This mode supports .dsk, .do, .po, .d13, .2mg, .2img, .nib, and .woz images. Obviously, .po images are assumed to be ProDOS-order, while .dsk, .do, and .d13 images are assumed to be DOS-order. If this is a bad assumption for your image (which it shouldn't be in the vast majority of cases), just change the image's extension accordingly. Given that .2mg, .2img, .nib, and .woz images are either flux images where the order doesn't matter or have a header that tells ESFloppy the correct order, they'll always be mounted with the correct order, no assumptions necessary.

There are two primary types of Disk ][ disks: 16-sector disks (.dsk, .do, .po, and most .2mg, .2img, .nib, and .woz images) and 13-sector disks (.d13 and certain .2mg, .2img, .nib, and .woz images). The vast majority of disks are 16-sector, and most Apple ][ models have a disk controller that isn't even capable of reading 13-sector disks at all. I included 13-sector support for the few people who might actually use it, but if you're not sure if your machine can read 13-sector disks, then the answer is that it probably can't. So if you insert an image and ESFloppy reports that it's 13-sector, just go ahead and eject it unless you're confident that you have a 13-sector disk controller.

WOZ images will be mounted as read-only if the read-only bit is set in their INFO header. To indicate this, a "lock" icon will be displayed as seen in the screenshot above.

#### Dual Disk ][
<img src="images/28_status_dual_disk2.png" width="400" />

Dual Disk ][ mode emulates two Disk ][ drives at once, and is compatible with all Apple ][ models except the IIc. It doesn't work with the IIc because the IIc doesn't have any floppy ports capable of supporting two drives at once. You can get it to work by coming up with a convoluted arrangement involving a DB19 Adapter combined with a Disk ][ Adapter, but if you're interested in trying to get this to work, you're probably also technical enough to figure out how to get this connected, so I'll leave this to you.

Note that only Drive 1 is bootable; the Apple ][ is physically incapable of booting from Drive 2.

Otherwise, this mode is the same as [Single Disk \]\[ mode](#single-disk-), so go read that for info about disk images and stuff.

#### Internal Disk ///
<img src="images/29_status_int_disk3.png" width="400" />

Internal Disk /// mode emulates the single internal 5.25" floppy drive found within the Apple /// computer. This drive is pretty much identical to the Disk ][, with a couple of interesting differences that you don't need to read about unless you're curious:

- The drive has a "sticky RDA" feature that the Apple /// can use to detect when the user has switched disks. If the disk has been switched, the drive will force the RDA (read data) signal high, telling the OS that there's a new disk in the drive, until the Apple /// "unsticks" it.
- Drive enable is decoupled from motor enable so that you can simultaneously have the motors of one internal and one external floppy enabled at once, while only having one of these drives actually selected. This greatly speeds up disk copies on real drives since they don't have to spin up and down all the time, but doesn't do much of anything for an emulator.
- The Disk ///'s connector is 26 pins instead of 20 pins, allowing for 3 drive selects to all be carried on the same connector. This allows daisy-chaining of up to 3 drives on the external port (although NOT on the internal one that we're using in this mode).

In Internal Disk /// mode, ESFloppy supports .dsk, .do, .po, .2mg, .2img, .nib, and .woz images. And just like the Disk ][ modes, .po images are assumed to be in ProDOS order, while .do and .dsk are assumed to be in DOS order, and the order is auto-detected or irrelevant for .2mg, .2img, .nib, and .woz.

The Apple /// only supports 16-sector disks, so there's no 13-sector versus 16-sector issue to worry about here like there was for the Disk ][ modes. 13-sector images won't even show up in Disk /// mode.

#### External Disk ///
<img src="images/30_status_ext_disk3.png" width="400" />

External Disk /// mode emulates up to 3 external Disk /// drives attached to your Apple ///'s external floppy port. Note that external floppy drives are NOT bootable on the Apple ///. They can be used for extra data storage, but the system is incapable of booting from them.

You might notice that ESFloppy numbers the drives as 2, 3, and 4 instead of 1, 2, and 3. This is intentional; SOS refers to the internal drive as Drive 1 and the external drives as Drives 2-4, so I wanted to keep my numbering consistent with that.

If some of the external drives don't show up in SOS, you probably need to boot from the System Utilities disk, run the System Configuration Program, and update the drive count in SOS.DRIVER to 4 to indicate that you have 1 internal and 3 external drives.

Other than that, everything about this mode is identical to [Internal Disk ///](#internal-disk-) mode, so go read that section for info about disk images and some fun technical details about the drives!

#### SmartPort HD
<img src="images/31_status_smartport_hd.png" width="400" />

SmartPort HD mode emulates up to 4 simultaneous SmartPort hard drives on compatible Apple ][ models. The IIc (with any ROM version other than version 255), IIc+, and IIgs support SmartPort right out of the box, but you'll need a SmartPort card of some kind for other models.

This mode supports .dsk, .hdv, .do, .po, .2mg, and .2img disk images of any size. But ProDOS can only use up to 32MB, so there's not really a reason to use a disk image any larger than that. Here, .po images are assumed to be in ProDOS order, while .dsk, .hdv, and .do images are assumed to be in DOS order. ESFloppy will autodetect the sector order for .2mg and .2img.

Just like the Hard Disk 20, SmartPort hard disks are by nature NOT hot-pluggable, so if you insert a new image while your Apple ][ is running, the machine won't be able to see it until you reboot.

Because of how SmartPort daisy chaining works, you must fill the hard disk slots starting at slot 1 and working up to slot 4. You can't have any gaps in your list, like having slots 1 and 3 filled with slot 2 empty. ESFloppy enforces these requirements for you, so you shouldn't ever have to worry about manually ensuring this.

Be careful not to eject a hard disk while your Apple ][ is using it! Make sure the machine is in a steady state with all files saved to disk before ejecting an image and inserting another.

#### UniDisk 3.5"
<img src="images/32_status_unidisk.png" width="400" />

UniDisk 3.5" mode emulates up to 4 simultaneous UniDisk 3.5" 800K floppy drives on compatible Apple ][ models. The UniDisk 3.5" uses SmartPort, so the compatibility list here is the same as it was for SmartPort HD mode; the IIc (with a ROM version other than 255), the IIc+, and the IIgs work out of the box, while other models need a SmartPort card.

In UniDisk 3.5" mode, you can use .dsk, .do, .po, .2mg, and .2img images, with the same assumptions about DOS vs ProDOS order that the other Apple ][ modes use. Note that they need to be 800K in size since this is an 800K drive.

Even though this mode uses SmartPort and has 4 units just like SmartPort HD, there is no restriction requiring you to fill the slots with disks in order from 1 to 4 like there is in that mode. This is because these drives use removable media, and so all 4 drives are always reported to be online even if there's no disk inserted, meaning that there's always a chain of 4 drives available.

Also, unlike SmartPort HD mode, disks ARE hot-swappable in this mode since they're floppy disks and not fixed hard disks.

### The File Picker
When you press SEL on the status screen to load a disk image, you get brought here to the file picker. It looks like this:

<img src="images/13_picker_sony.png" width="400" />

Note that the title bar will be slightly different depending on the emulation mode (and which drive you're inserting into in the multi-drive modes), but otherwise the picker is identical between modes.

If you ever enter the picker by accident and want to exit to the status screen without inserting a disk, just press and hold SEL for half a second. The picker will disappear and the status screen comes back.

Otherwise, if you actually want to insert an image, then simply use the NEXT/PREV buttons to scroll up and down through the list of images/directories on your SD card. Notice that directories have a little folder icon next to them, whereas images don't.

There's a little suffix appended to the end of each image filename that states what kind of image we detected it to be, such as 400K, 800K, Twiggy, and so on.

Highlighting any image or directory whose name doesn't fit entirely on the screen will cause the name to scroll so that the whole thing is visible.

You can enter directories with SEL. Whenever you're in a subdirectory, you'll notice a ".." file entry appear at the top of the file list with a little arrow icon next to it; select this to go back up one directory. You can see this in the image above.

If your image isn't visible in the file picker, but you're sure it's on the SD card, take a look at [this troubleshooting question](#my-image-file-doesnt-show-up-in-the-file-picker-at-all-why) to see how ESFloppy enumerates images and what may cause yours to get rejected.

Once you've found the image you want to open, just highlight it and hit SEL. You'll be returned to the status screen and should see it get inserted into your drive!

# Troubleshooting

## Error Screens
There are several error screens that can pop up during use, but realistically there are probably only two that you'll ever see. You can dismiss any of these by pressing the SEL button. Actually, you can press any of the 3 buttons, but I only had room to fit "Press SEL" on the OLED!

### Error: Image already loaded in another drive!

<img src="images/16_err_already_loaded.png" width="400" />

Unless something goes horribly wrong, you should only ever see this message in the multi-drive modes. It'll pop up if you ever try to insert the same disk image into multiple drives, which obviously isn't allowed because letting two drives write to the same disk at the same time is a recipe for data corruption. Just dismiss the message and insert a different disk.

### Error: Image file contains more than 64 fragments!

<img src="images/15_err_too_fragmented.png" width="400" />

This means that your image file is fragmented into more than 64 distinct pieces on the SD card. You'd have to get INSANELY unlucky to have an image get split into that many fragments, but if this happens to you, then I'd suggest plugging the SD card into your computer, duplicating the offending image, deleting the original fragmented one, and then renaming the duplicate to have the same name as the original. Hopefully the duplicate isn't as fragmented; you'd have to have some truly abysmal luck for it to still be just as bad. If you're curious about why images with more than 64 fragments are even a problem to begin with, go read the [Technical Details](#technical-details) section down below.

Just be glad that ESFloppy isn't like other emulators that require the file to be in one single fragment or else it gets rejected!

### Any Other Error Message

If you get any other sort of error message, something probably went wrong when opening your disk image. ESFloppy does a bunch of checks on its images before even allowing them to be shown in the file picker to begin with, so theoretically these should never come up, but you never know. If you get any of them, it points to a corrupt/bad image. Or perhaps a bad assumption on my part somewhere deep within the code...

## The emulator is really intermittent with disk reads/writes randomly failing and data getting corrupted. What's wrong?
Your SD card is probably flaky. Make sure you're using a good-quality SD card from a brand that people have actually heard of before. I like [these 64GB PNY cards](https://www.amazon.com/dp/B0BF5XMJCM/), but any good-quality card should be fine.

## My image file doesn't show up in the file picker at all. Why?
The file picker does some image integrity checks while building its list of images and refuses to show anything that doesn't pass these checks. So if your image isn't showing up, then it's probably failing one or more of them. The checks are:

- Does the image name start with a ```.``` character, or is it in a directory called ```System Volume Information```? If so, then it's probably supposed to be a hidden/system file, so don't show it.
- Is the file named ```esfloppy_fw.bin```? If so, it's a firmware update file, not a disk image, so don't show it.
- Does the image have a valid extension? If not, don't show it. See the [extension table](#preparing-an-sd-card) from earlier to see what's valid in each mode.
- If the image is NOT a DC42, is its size valid for the current emulation mode? If not, don't show it. Valid sizes are:
    - 871,424 bytes for Twiggy mode.
    - 409,600 or 819,200 bytes for .dsk, .img, and .image files or any size less than or equal to 803,328 bytes for .sit, .hqx, and .bin files in the 400K/800K modes.
    - Any nonzero multiple of 512 bytes for Hard Disk 20 mode.
    - 143,360 or 116,480 bytes for .dsk, .do, .d13, or .po images, or any size whatsoever for .2mg, .img, .nib, and .woz images in the single and dual Disk ][ modes.
    - 143,360 bytes for .dsk, .do, or .po images, or any size whatsoever for .2mg, .img, .nib, and .woz images in the internal and external Disk /// modes.
    - Any nonzero multiple of 512 bytes for SmartPort HD mode.
    - 819,200 bytes for UniDisk 3.5" mode.
- If the image IS a DC42, does the image type in the header metadata match the current emulation mode? Do the data/tag field sizes in the header match the actual sizes of these fields in the file? Do these sizes match what we'd expect for an image in the current emulation mode? If the answer to any of these is no, then don't show it.
- Are there more than 256 valid images and subdirectories in the directory? If so, only the first 256 that were copied onto the card are listed. If you're in a subdirectory, one of these slots is taken up by the ```..``` entry, so in that case only 255 can be shown.

# Future Enhancements
As I touched on earlier, there are some improvements I want to make to ESFloppy. Whether these all ever actually get done is a very big question, but they're at least in the back of my mind.

- Add support for 1.44MB Sony drives.
- ~~Add .sit, .hqx, and .bin archive encapsulation in the Sony 400K/800K modes.~~ - Done!
- ~~Add support for .woz, .2mg, and .nib images in the Disk ][ and /// modes.~~ - Done!

# Technical Details
If you just want to use ESFloppy and don't care about how it works, then don't bother reading this section!

I think the best way to explain how ESFloppy works is to compare/contrast it with how Floppy Emu works. A lot of my design decisions were attempts to optimize the Floppy Emu hardware around the much more capable ESP32, so that seems like a natural way to discuss things. I'm not going to bother discussing GCR, sector formats, or anything else like that here since that information is available elsewhere (and in the heavily-commented source code here too); this is going to focus on my higher-level design decisions.

## How the Floppy Emu Works
The Floppy Emu design revolves around two main chips: an ATmega1284 microcontroller (think of it as somewhere in between the Arduino Uno's ATmega328 and the Arduino Mega's ATmega2560) and a Xilinx XC9572XL CPLD (basically a really tiny/pathetic FPGA). The microcontroller serves up the UI on the OLED and communicates with the SD card to read/write image data, but never actually reads or writes flux data. That's the job of the CPLD, which is programmed to receive 8-bit GCR-encoded values from the microcontroller over a parallel bus and send them out as flux transitions on the read data (RDA) line with the precise timing that's necessary. It also does the reverse: sensing flux transitions on the write data (WRD) line and converting them into 8-bit GCR values that are sent to the microcontroller over the same bus. There are also a few handshake and special-purpose communications signals between the CPLD and the microcontroller, but that's the gist of it.

In addition to handling the raw flux transitions, the CPLD also implements the drive's register-level interface. Sony 3.5" drives have a full register file that can be accessed by the host machine, and the CPLD monitors the register addressing and other control signals from the host computer and puts out the appropriate data automatically, offloading even more work from the microcontroller.

This division of labor allows a relatively slow microcontroller like the ATmega1284 to keep up with the incredibly time-sensitive task of sending out flux transitions precisely every couple of microseconds; all it has to do is read a sector from the SD card and then send a byte of that sector to the CPLD. It can then go do whatever it wants while the CPLD sends out the data, after which the CPLD lets the 1284 know it's ready for more data and we give it another byte. Super easy, and it works the same way for writes just in reverse!

But what about the obvious bottleneck of SD card access speeds? SD cards, especially low-quality ones, can have long access times (especially during writes, which can sometimes spike up to 70 or more ms per track), and this is completely unacceptable in an environment where we need to be reloading the CPLD every 8 bits that it sends out. Well, it's actually not quite as hopeless as it initially sounds. While it is true that we can't miss a reload of the CPLD while we're in the middle of sending out a sector, we actually CAN miss a bunch of reloads (within reason) when in between sectors. A real GCR-encoded disk fills the inter-sector gap (the space between sectors) with a repeating "self-sync" pattern of ```1111111100```, and the floppy controller on the Mac/Lisa is perfectly fine with this; as long as it sees this pattern, it just assumes the disk hasn't spun around to the next sector yet. So if we need some time to load/store data to the SD card, we just wait until we're done with the current sector, start the SD card op, and then keep sending out this pattern until the op is done. Sure, this might result in an inter-sector gap that's waaayyy bigger than the gap on a real disk, but the only consequence of this is slightly slower access times. In fact, this self-sync behavior is built right into the CPLD; if the microcontroller fails to reload it when it requests a reload, it assumes that it's busy and starts sending out the sync pattern automatically.

Based on my (admittedly shallow) analysis of this particular aspect of its architecture, older versions of the Floppy Emu appeared to read/write the disk image a sector at a time, so every single time the disk spun from one sector to another, the SD card had to be accessed to load the next one and a bunch of self-sync would have to be inserted. I think this has been changed on later versions to read in and write out an entire track at a time though, which is a lot more efficient because now you only need to do one read/write per track instead of one read/write for every single sector in the track.

Speaking of SD card reads/writes, Floppy Emu requires that all files on the SD card be stored in contiguous sectors on the card (as opposed to being fragmented), and will refuse to use the disk image with a "file not contiguous" error if this isn't the case. Normally, reading or writing a file requires looking up the address of each sector of the file in the card's FAT, which adds a ton of unnecessary reads and seeks that waste a lot of time. This is necessary since the file could be split up (fragmented) into a bunch of different random locations on the card, but if the file is contiguous, then we don't even need to use the FAT since we can just store the start address of the file and offset from there to whichever sector we want. So that's exactly what the Floppy Emu does for the sake of efficiency. The catch is that it's INCREDIBLY annoying; it seems like half the time you copy a file over to your SD card, it ends up not being contiguous, and then you've got to waste 10 minutes trying to repeatedly copy it over until you get lucky and get it to be contiguous.

## How ESFloppy Works
ESFloppy does things a bit differently. Everything is done on an ESP32-S3 microcontroller; no CPLDs or other additional hardware are necessary, although we still implement a similar division of labor.

Thanks to the ESP32-S3's "blazing-fast" 240MHz clock, we're actually able to bit-bang flux transitions with the microsecond-level precision that's necessary. In fact, we even have time to execute dozens of lines of code BETWEEN every bit-bang, so the drive's full register file interface can get implemented and handled in between flux pulses. This is a little more difficult than I'm making it out to be, and gets harder on Twiggy because you have to emulate two drives simultaneously and, unlike the Sony, you have to output register data on a separate pin from flux data, but the general idea should be pretty clear.

But what happens if we need to read/write the SD card or run the UI loop? Well, now we've got a big problem that Floppy Emu didn't have. Remember, Floppy Emu's CPLD would automatically insert self-sync bytes whenever the microcontroller was off doing SD card stuff, but we aren't able to do that because if we're in the middle of an SD card op, our bit-banging logic will be blocked until the op is done! This will greatly confuse the host's floppy controller and everything will break. So what do we do?

Well luckily, the ESP32-S3 has not one, but TWO cores! So you can probably see where this is going: stick all of the time-sensitive bit-banging and interface logic on one core (the "interface core"), and put all of the SD card and UI logic on the other core (the "SD core"). Now, when the interface core needs to talk to the SD card, it just sends a request over to the SD core and waits for a response. Meanwhile, it can send out self-sync or do whatever else it needs to do. The SD core then sends the data back over whenever it's retrieved and encoded to GCR and the interface core can get to work again. The same thing can happen in the other direction too: when you insert a disk image in the UI, the SD core sends some data to the interface core specifying that a disk is inserted and its parameters, and if you request an eject, then the SD core forwards the request to the interface core and waits for an acknowledgement that it's complete.

So when you really think about it, we divided things in a very similar way to the Floppy Emu with its microcontroller and CPLD with our interface core and SD core, with the interface core being the equivalent of the CPLD and the SD core being the equivalent of the microcontroller. The nice thing about our solution though is that the absence of the (no longer manufactured) CPLD lowers costs and makes things simpler.

Just like Floppy Emu, we really want to avoid having to go through the FAT during each file read/write to save time, but that runs us into the same problem of requiring that the image be contiguous. In ESFloppy 1.0, I just begrudgingly accepted that images would need to be contiguous, but it was so annoying that I decided to look into this a little more for the 2.0 release. And I came up with a clever solution that allows us to bypass the FAT while still supporting fragmented files. We simply parse the FAT one single time when we initially open the file, identify each fragment, and fill an array with the start address and file sector number of each fragment. Then, at runtime, we just use the array as our "FAT" to figure out where we need to read/write from, except that it's near instantaneous since the array is in RAM instead of on the SD card. The only catch is that files with more fragments than we have array slots will be rejected, but the array currently has 64 slots, which is more than enough for almost any floppy image and should rarely cause problems even for large hard drive images [unless you get horribly unlucky](#error-image-file-contains-more-than-64-fragments). Pretty clever solution, right?

Oh yeah, one other thing you may have always wondered about on Floppy Emu and that's present on ESFloppy too: why are there separate Mac 3.5" and Lisa 3.5" emulation modes? The Mac and Lisa use the same 3.5" Sony drive, right, so why do we need a different emulation mode for each one? Well, I didn't understand why either until I started working on this project, but it's for a few main reasons, two of which are related to disk speed.

First up, the Lisa expects disks to spin at a different speed than what the Mac expects. For whatever reason, in every single speed zone, the Lisa spins the disk slightly faster than the Mac, and the TACH (tachometer) signal must reflect the proper speed or else the host system will keep trying to adjust the disk speed for a while before eventually failing. As an emulator, we don't care about adjusting disk speed, so we just hard-code TACH to output the "perfect" speed that the floppy controller expects to see, and we need to send a different "perfect" speed depending on whether it's connected to a Lisa or Mac, hence the two different modes. The second reason for the two modes is because of a bug that Steve Chamberlain found in the 64K Mac ROM. The Mac tries to confirm that it's capable of adjusting disk speed by varying the PWM signal and then sampling TACH to make sure that it's changing. We don't respond to PWM since we always output a perfect TACH signal, and this is a problem for the Mac because it samples the same speed on TACH twice, subtracts the two, gets zero, and then uses that zero as a divisor, causing a divide by zero exception. Clearly the programmers never expected the speed to remain perfectly constant between samples. So the solution here is to constantly "flutter" the frequency of TACH around its perfect value so that the Mac always samples two different values, but to only do this when we're connected to a Mac.

There are a couple more minor reasons as well that I won't go into as much detail about. First, the Mac expects the STEP register to say that a step is complete immediately and for the drive to signal that the step is truly finished with the READY register, whereas the Lisa ignores READY and expects STEP to only get asserted once the step truly completes. And second, the Mac expects to see sector 0 immediately after finishing the format of a track, and will fail the format if it sees any other sector, whereas the Lisa is fine with seeing any sector whatsoever, which saves a bit of time on each track. A prime example of the Lisa's superior design!

And those few things are essentially the whole reason why the Mac and Lisa 3.5" emulation modes exist. These sorts of subtle differences that you would never discover unless you dive really deep are super fascinating to me!

# AI Disclosure
Some people might want to know if/how I used AI to help with this project (and all of my projects in general). My general rule here is that, for any project that I genuinely care about and that could be a good learning opportunity for me (ESFloppy, LisaFPGA, ESProFile, and all my other major stuff), I want to write all of the code myself, so zero AI-generated code can be found here with the exception of the LUT and bitmap arrays listed below. This list is exhaustive, so anything that you don't see in the list isn't AI.

- I'm NOT an artist (I think my LisaDraw cat is prime evidence of this), so I had Claude generate most of the icons (and corresponding data arrays) used in the ESFloppy UI. I also had it extract the Lisa 1 and Lisa 2 icons from the Lisa font, and it converted my own cat drawings/images into the bitmaps that you see throughout the UI.
- I couldn't find any OLED fonts that met my requirements, so I asked Claude to take an existing u8g2 font (profont11) and modify it to make it the proper height for the OLED.
- The "screenshots" of the OLED that you see in this readme aren't real pictures of the OLED; they're pixel-perfect recreations generated by Claude directly from my code. I was struggling to get pictures of the real OLED without rolling shutter being a problem, and these are a huge improvement over that.
- Claude generated many of the LUTs in the code; I would tell it what data they needed to contain and it would spit out a nicely-formatted array. Some examples are the TACH divider LUTs, sectors per track LUTs, and GCR tables.
- I used Claude extensively for data analysis while debugging. Whenever I had a logic analyzer trace of a floppy read/write and needed to find patterns in it or track down a fleeting event, I'd give it the CSV and ask it to find the event, generate a histogram of flux transition pulse widths, or compare the visible sector data to what I expected it to be and note where it differs, to name a few cases.
- There were several particularly difficult debugging sessions where I had to enlist Claude's help to find the problem. But I always implemented the fix myself, because where's the fun in having it fix everything for me?

# Contact Me!
Feel free to email me at alexelectronicsguy@gmail.com if you need help, find any bugs, or have any questions/comments!

# Changelog
8/18/2026 - Initial ESFloppy 1.0 release.

12/12/2026 - ESFloppy hardware and firmware 2.0 release. This is the first release of the standalone ESFloppy PCB, and the firmware has been completely overhauled with TONS of quality-of-life improvements, as well as the new HD20, Disk ][, Disk ///, and SmartPort emulation modes.