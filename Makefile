# Compila o sysmodule e o overlay e monta a estrutura do cartão SD em out/.
.PHONY: all sysmodule overlay dist clean

all: dist

sysmodule:
	@$(MAKE) --no-print-directory -C sysmodule

overlay:
	@$(MAKE) --no-print-directory -C overlay

dist: sysmodule overlay
	@rm -rf out
	@mkdir -p out/switch/.overlays
	@cp -r sysmodule/out/. out/
	@cp overlay/jksv-ftp.ovl out/switch/.overlays/
	@echo "[DONE] copie o conteudo de out/ para a raiz do cartao SD"

clean:
	@$(MAKE) --no-print-directory -C sysmodule clean
	@$(MAKE) --no-print-directory -C overlay clean
	@rm -rf out
