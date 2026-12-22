all:
	$(MAKE) -C ../modules/usb/usbd-ra
	$(MAKE) -C iop
	$(MAKE) -C ee

test:
	sh tests/run.sh

clean:
	$(MAKE) -C ../modules/usb/usbd-ra clean
	$(MAKE) -C iop clean
	$(MAKE) -C ee clean
