CC ?= gcc
LD ?= ld
CFLAGS = -m32 -ffreestanding -nostdlib -fno-stack-protector -fno-pic -fno-pie -fcf-protection=none \
         -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns -mno-mmx -mno-sse -O2 -Wall -Wextra -MMD
OBJS = $(addprefix src/,boot.o hw.o input.o disk.o fb.o string.o fs.o gui.o logo.o shell.o tools.o games.o net.o rtl8139.o web.o crypto.o pubkey.o x509.o tls.o pci.o nic.o bcm57780.o ahci.o hda.o usb.o athn_hal.o ath.o wlan.o ai.o needle.o loom_atom.o tact.o devices.o studio.o planner.o rules.o reason.o verify.o nicmore.o nvme.o xhci.o agent.o atom_blob.o)

all: os.iso
src/%.o: src/%.c
	$(CC) $(CFLAGS) -c $< -o $@
# the model engine is the only code that uses SSE
src/tact.o: CFLAGS += -msse2 -mfpmath=sse -mstackrealign -O3 -fno-math-errno -fassociative-math -fno-signed-zeros -fno-trapping-math
src/needle.o: CFLAGS += -msse2 -mfpmath=sse -mstackrealign -O3 -fno-math-errno
# OpenBSD code compiled as it is
src/athn_hal.o: CFLAGS += -Wno-unused-variable -Wno-unused-parameter -Wno-sign-compare -Wno-unused-const-variable -Wno-missing-field-initializers -Wno-unused-but-set-variable -Wno-type-limits
src/ath.o: CFLAGS += -Wno-unused-variable -Wno-unused-parameter -Wno-sign-compare -Wno-unused-const-variable -Wno-missing-field-initializers
src/boot.o: src/boot.S
	$(CC) -m32 -c $< -o $@
kernel.elf: $(OBJS) src/linker.ld
	$(LD) -m elf_i386 -T src/linker.ld -o $@ $(OBJS)
GRUBCFG ?= boot/grub.cfg
# the model is put inside the ISO and loaded by GRUB at boot
HF = https://huggingface.co/Abdalrahman/needle-rs-safetensors/resolve/main
needle.safetensors vocab.txt:
	curl -fL -o $@.part $(HF)/$@
	mv $@.part $@
needle.bin: needle.safetensors vocab.txt tools/pack_needle.py
	python3 tools/pack_needle.py needle.safetensors vocab.txt $@
os.iso: kernel.elf boot/grub.cfg boot/orama-bg.png tact.bin
	mkdir -p iso/boot/grub
	cp kernel.elf tact.bin iso/boot/
	cp boot/grub.cfg boot/orama-bg.png iso/boot/grub/
	mkdir -p iso/licenses && cp LICENSE THIRD-PARTY.md LICENSES/* iso/licenses/
	grub-mkrescue -o $@ iso/
KVM = $(shell test -w /dev/kvm && echo -enable-kvm -cpu host || echo -cpu max)
disk.img:
	dd if=/dev/zero of=$@ bs=1M count=2
run: os.iso disk.img
	qemu-system-i386 $(KVM) -cdrom os.iso -boot d -m 2048 -drive file=disk.img,format=raw,if=ide,index=0 \
		-netdev user,id=n0 -device rtl8139,netdev=n0
test:
	sh tools/test.sh
# QEMU also emulates SATA/AHCI and HD Audio, to try those drivers safely
run-ahci: os.iso disk.img
	qemu-system-i386 $(KVM) -cdrom os.iso -boot d -m 2048 \
		-device ich9-ahci,id=a -drive file=disk.img,format=raw,if=none,id=d -device ide-hd,drive=d,bus=a.0 \
		-netdev user,id=n0 -device rtl8139,netdev=n0 -device intel-hda -device hda-duplex
run-usb: os.iso disk.img
	qemu-system-i386 $(KVM) -cdrom os.iso -boot d -m 2048 -device usb-ehci,id=e \
		-device usb-kbd,bus=e.0 -device usb-mouse,bus=e.0 -netdev user,id=n0 -device rtl8139,netdev=n0
clean:
	rm -rf src/*.o src/*.d kernel.elf os.iso iso build
-include $(OBJS:.o=.d)

src/atom_blob.o: atom.bin
	objcopy -I binary -O elf32-i386 -B i386 atom.bin $@

src/reason.o: src/reason.bin src/reason_ids.h
