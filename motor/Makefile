CC      ?= gcc
CFLAGS  ?= -std=c99 -O2 -Wall -Wextra -Wno-unused-parameter \
           -Werror=format -Werror=format-extra-args
BASE    ?= ../assets-v79

# Nucleo: rb4.c inclui rb4_v71.inc e rb4_cena.inc (que inclui
# stb_image.h); sem declarar os .inc, editar um deles deixava
# binario velho sem recompilar.
CORE    := src/rb4.c src/rb4.h src/rb4_v71.inc src/rb4_cena.inc \
           src/rb4_fonte.inc src/rb4_cena_idx.inc \
           src/stb_image.h
AUDIO   := src/rb4_audio.c src/rb4_audio.h

all: rb4_native test_motor test_v71 test_v73 test_v75 test_v78 \
     test_v79 test_v80 test_v81 test_v82 test_v83 test_v84 test_v85 test_v86 test_v87 test_v88 test_v89 test_v90 test_v91 test_v92 test_v93 test_v94 test_v96 test_v98 test_v99 test_v100 test_v101 test_v102 test_v103 test_v104 test_v105 test_v106 test_v107 test_v108 test_v109 test_v110 test_v111 test_v112 test_v113 test_v114 test_v115 test_v116 test_v117 test_v118 test_v119 test_v120 test_v121 test_v122 test_v123 test_v124 test_v125 test_v126 test_v127 test_v128 test_v129 test_v130 test_v131 test_v132 test_v133 test_v134 test_v135 test_v136 test_v137 test_v138 test_v139 test_v140 test_v141 test_v142 test_v143 test_v144 test_v145 test_v146 test_v147 test_v148 test_v149 test_v150 test_v151 test_v152 test_v153 test_v154 test_v155 test_audio test_travessia

rb4_native: src/main_native.c $(CORE)
	$(CC) $(CFLAGS) -o $@ src/main_native.c src/rb4.c -lm -lz

test_motor: tests/test_motor.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_motor.c src/rb4.c -lm

test_v71: tests/test_v71.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v71.c src/rb4.c -lm

test_v73: tests/test_v73.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v73.c src/rb4.c -lm

test_v75: tests/test_v75.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v75.c src/rb4.c -lm

test_v78: tests/test_v78.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v78.c src/rb4.c -lm

test_v79: tests/test_v79.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v79.c src/rb4.c -lm

test_v80: tests/test_v80.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v80.c src/rb4.c -lm

test_v81: tests/test_v81.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v81.c src/rb4.c -lm

test_v82: tests/test_v82.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v82.c src/rb4.c -lm

test_v83: tests/test_v83.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v83.c src/rb4.c -lm

test_v84: tests/test_v84.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v84.c src/rb4.c -lm

test_v85: tests/test_v85.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v85.c src/rb4.c -lm

test_v86: tests/test_v86.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v86.c src/rb4.c -lm

test_v87: tests/test_v87.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v87.c src/rb4.c -lm

test_v88: tests/test_v88.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v88.c src/rb4.c -lm

test_v89: tests/test_v89.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v89.c src/rb4.c -lm
test_v90: tests/test_v90.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v90.c src/rb4.c -lm
test_v91: tests/test_v91.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v91.c src/rb4.c -lm
test_v92: tests/test_v92.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v92.c src/rb4.c -lm
test_v93: tests/test_v93.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v93.c src/rb4.c -lm
test_v94: tests/test_v94.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v94.c src/rb4.c -lm

test_v96: tests/test_v96.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v96.c src/rb4.c -lm

test_v98: tests/test_v98.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v98.c src/rb4.c -lm

test_v99: tests/test_v99.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v99.c src/rb4.c -lm

test_v100: tests/test_v100.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v100.c src/rb4.c -lm

test_v101: tests/test_v101.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v101.c src/rb4.c -lm

test_v102: tests/test_v102.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v102.c src/rb4.c -lm

test_v103: tests/test_v103.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v103.c src/rb4.c -lm

test_v104: tests/test_v104.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v104.c src/rb4.c -lm

test_v105: tests/test_v105.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v105.c src/rb4.c -lm
test_v106: tests/test_v106.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v106.c src/rb4.c -lm
test_v107: tests/test_v107.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v107.c src/rb4.c -lm

test_v108: tests/test_v108.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v108.c src/rb4.c -lm

test_v109: tests/test_v109.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v109.c src/rb4.c -lm

test_v110: tests/test_v110.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v110.c src/rb4.c -lm

test_v111: tests/test_v111.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v111.c src/rb4.c -lm

test_v112: tests/test_v112.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v112.c src/rb4.c -lm

test_v113: tests/test_v113.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v113.c src/rb4.c -lm

test_v114: tests/test_v114.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v114.c src/rb4.c -lm

test_v115: tests/test_v115.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v115.c src/rb4.c -lm

test_v116: tests/test_v116.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v116.c src/rb4.c -lm

test_v117: tests/test_v117.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v117.c src/rb4.c -lm

test_v118: tests/test_v118.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v118.c src/rb4.c src/rb4_audio.c -lm

test_v119: tests/test_v119.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v119.c src/rb4.c src/rb4_audio.c -lm

test_v120: tests/test_v120.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_v120.c src/rb4.c -lm

test_v121: tests/test_v121.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v121.c src/rb4.c src/rb4_audio.c -lm

test_v122: tests/test_v122.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v122.c src/rb4.c src/rb4_audio.c -lm

test_v123: tests/test_v123.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v123.c src/rb4.c src/rb4_audio.c -lm

test_v124: tests/test_v124.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v124.c src/rb4.c src/rb4_audio.c -lm

test_v125: tests/test_v125.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v125.c src/rb4.c src/rb4_audio.c -lm

test_v126: tests/test_v126.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v126.c src/rb4.c src/rb4_audio.c -lm

test_v127: tests/test_v127.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v127.c src/rb4.c src/rb4_audio.c -lm

test_v128: tests/test_v128.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v128.c src/rb4.c src/rb4_audio.c -lm

test_v129: tests/test_v129.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v129.c src/rb4.c src/rb4_audio.c -lm

test_v130: tests/test_v130.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v130.c src/rb4.c src/rb4_audio.c -lm
test_v131: tests/test_v131.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v131.c src/rb4.c src/rb4_audio.c -lm

test_v132: tests/test_v132.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v132.c src/rb4.c src/rb4_audio.c -lm
test_v133: tests/test_v133.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v133.c src/rb4.c src/rb4_audio.c -lm
test_v134: tests/test_v134.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v134.c src/rb4.c src/rb4_audio.c -lm
test_v135: tests/test_v135.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v135.c src/rb4.c src/rb4_audio.c -lm
test_v136: tests/test_v136.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v136.c src/rb4.c src/rb4_audio.c -lm
test_v137: tests/test_v137.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v137.c src/rb4.c src/rb4_audio.c -lm
test_v138: tests/test_v138.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v138.c src/rb4.c src/rb4_audio.c -lm
test_v139: tests/test_v139.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v139.c src/rb4.c src/rb4_audio.c -lm
test_v140: tests/test_v140.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v140.c src/rb4.c src/rb4_audio.c -lm
test_v141: tests/test_v141.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v141.c src/rb4.c src/rb4_audio.c -lm
test_v142: tests/test_v142.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v142.c src/rb4.c src/rb4_audio.c -lm
test_v143: tests/test_v143.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v143.c src/rb4.c src/rb4_audio.c -lm
test_v144: tests/test_v144.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v144.c src/rb4.c src/rb4_audio.c -lm
test_v145: tests/test_v145.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v145.c src/rb4.c src/rb4_audio.c -lm
test_v146: tests/test_v146.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v146.c src/rb4.c src/rb4_audio.c -lm
test_v147: tests/test_v147.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v147.c src/rb4.c src/rb4_audio.c -lm
test_v148: tests/test_v148.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v148.c src/rb4.c src/rb4_audio.c -lm
test_v149: tests/test_v149.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v149.c src/rb4.c src/rb4_audio.c -lm
test_v150: tests/test_v150.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v150.c src/rb4.c src/rb4_audio.c -lm

test_v151: tests/test_v151.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v151.c src/rb4.c src/rb4_audio.c -lm
test_v152: tests/test_v152.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v152.c src/rb4.c src/rb4_audio.c -lm

test_v153: tests/test_v153.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v153.c src/rb4.c src/rb4_audio.c -lm

test_v154: tests/test_v154.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v154.c src/rb4.c src/rb4_audio.c -lm

test_v155: tests/test_v155.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v155.c src/rb4.c src/rb4_audio.c -lm

test_v157: tests/test_v157.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v157.c src/rb4.c src/rb4_audio.c -lm

test_v158: tests/test_v158.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v158.c src/rb4.c src/rb4_audio.c -lm

test_v161_frenteB: tests/test_v161_frenteB.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v161_frenteB.c src/rb4.c src/rb4_audio.c -lm

test_v161_frenteC: tests/test_v161_frenteC.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v161_frenteC.c src/rb4.c src/rb4_audio.c -lm

test_v161d: tests/test_v161d.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v161d.c src/rb4.c src/rb4_audio.c -lm

test_v162: tests/test_v162.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v162.c src/rb4.c src/rb4_audio.c -lm

test_v164: tests/test_v164.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v164.c src/rb4.c src/rb4_audio.c -lm

test_v164_fisica: tests/test_v164_fisica.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v164_fisica.c src/rb4.c src/rb4_audio.c -lm

test_audio: tests/test_audio.c $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_audio.c src/rb4_audio.c -lm

test_travessia: tests/test_travessia.c $(CORE)
	$(CC) $(CFLAGS) -o $@ tests/test_travessia.c src/rb4.c -lm

# Suite rapida da v71. A travessia (bot nas fases 2-75) fica em
# alvo separado: e longa e falha de bot nao e necessariamente
# fase quebrada, entao nao entra no `test` de rotina.
# v81: gate completo na base atual + sintaxe da camada Xbox no
# host (foi assim que o UB de formato passou: nenhum teste
# tocava plataforma_xbox.c).
test: test_v71 test_v73 test_v75 test_v79 test_v80 test_v81 \
      test_v82 test_v84 test_v85 test_v96 test_v98 test_v99 test_v100 test_v101 test_v102 test_v103 test_v104 test_v105 test_v106 test_v107 test_v108 test_v109 test_v110 test_v111 test_v112 test_v113 test_v114 test_v115 test_v116 test_v117 test_v118 test_v119 test_v120 test_v121 test_v122 test_v123 test_v124 test_v125 test_v126 test_v127 test_v128 test_v129 test_v130 test_v131 test_v132 test_v133 test_v134 test_v135 test_v136 test_v137 test_v138 test_v139 test_v140 test_v141 test_v142 test_v143 test_v144 test_v145 test_v146 test_v147 test_v148 test_v149 test_v150 test_v151 test_v152 test_v153 test_v154 test_v155 test_audio check-plataforma
	./test_v71 $(BASE)
	./test_v73 $(BASE)
	./test_v75 $(BASE)
	./test_v79 $(BASE)
	./test_v80 $(BASE)
	./test_v81 $(BASE)
	./test_v82 $(BASE)
	./test_v84 $(BASE)
	./test_v85 $(BASE)
	./test_v96 $(BASE)
	./test_v98 $(BASE)
	./test_v99 $(BASE)
	./test_v100 $(BASE)
	./test_v101 $(BASE)
	./test_v102 $(BASE)
	./test_v103 $(BASE)
	./test_v104 $(BASE)
	./test_v105 $(BASE)
	./test_v106 $(BASE)
	./test_v107 $(BASE)
	./test_v108 $(BASE)
	./test_v109 $(BASE)
	./test_v110 $(BASE)
	./test_v111 $(BASE)
	./test_v112 $(BASE)
	./test_v113 $(BASE)
	./test_v114 $(BASE)
	./test_v115 $(BASE)
	./test_v116 $(BASE)
	./test_v117 $(BASE)
	./test_v118 $(BASE)
	./test_v119 $(BASE)
	./test_v120 $(BASE)
	./test_v121 $(BASE)
	./test_v122 $(BASE)
	./test_v123 $(BASE)
	./test_v124 $(BASE)
	./test_v125 $(BASE)
	./test_v126 $(BASE)
	./test_v127 $(BASE)
	./test_v128 $(BASE)
	./test_v129 $(BASE)
	./test_v130 $(BASE)
	./test_v131 $(BASE)
	./test_v132 $(BASE)
	./test_v133 $(BASE)
	./test_v134 $(BASE)
	./test_v135 $(BASE)
	./test_v136 $(BASE)
	./test_v137 $(BASE)
	./test_v138 $(BASE)
	./test_v139 $(BASE)
	./test_v140 $(BASE)
	./test_v141 $(BASE)
	./test_v142 $(BASE)
	./test_v143 $(BASE)
	./test_v144 $(BASE)
	./test_v145 $(BASE)
	./test_v146 $(BASE)
	./test_v147 $(BASE)
	./test_v148 $(BASE)
	./test_v149 $(BASE)
	./test_v150 $(BASE)
	./test_v151 $(BASE)
	./test_v152 $(BASE)
	./test_v153 $(BASE)
	./test_v154 $(BASE)
	./test_v155 $(BASE)
	./test_audio $(BASE)

check-plataforma:
	$(CC) -fsyntax-only -std=gnu99 -Wall -Wextra \
	  -Werror=format -Werror=format-extra-args \
	  -Wno-unused-parameter -Isrc \
	  -I../toolchain/xexkit/runtime \
	  ../xbox/src/plataforma_xbox.c

travessia: test_travessia
	./test_travessia $(BASE)

provas: rb4_native
	mkdir -p provas-v71
	./rb4_native provas $(BASE) provas-v71

bench: rb4_native
	./rb4_native bench $(BASE)

clean:
	rm -f rb4_native test_motor test_v71 test_v73 test_v75 test_v78 \
	      test_v79 test_v80 test_v81 test_v82 test_v83 test_v84 test_v85 test_v86 test_v87 test_v88 test_v89 test_v90 test_v91 test_v92 test_v93 test_v94 test_v96 test_v98 test_v99 test_v100 test_v101 test_v102 test_v103 test_v104 test_v105 test_v106 test_v107 test_v108 test_v109 test_v110 test_v111 test_v112 test_v113 test_v114 test_v115 test_v116 test_v117 test_v118 test_v119 test_v120 test_v121 test_v122 test_v123 test_v124 test_v125 test_v126 test_v127 test_v128 test_v129 test_v130 test_v131 test_v132 test_v133 test_v134 test_v135 test_v136 test_v137 test_v138 test_v139 test_v140 test_v141 test_v142 test_v143 test_v144 test_v145 test_v146 test_v147 test_v148 test_v149 test_v150 test_v151 test_v152 test_v153 test_v154 test_v155 test_audio test_travessia

.PHONY: all test travessia provas bench clean check-plataforma

test_v165: tests/test_v165.c $(CORE) $(AUDIO)
	$(CC) $(CFLAGS) -Isrc -o $@ tests/test_v165.c src/rb4.c src/rb4_audio.c -lm
