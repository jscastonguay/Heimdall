# Heimdall

Application Zephyr pour la carte **NUCLEO-H753ZI**. Elle expose une page web
pour consulter et commander les E/S, modifier le nom de l'appareil, configurer
le réseau IPv4 et un client MQTT configurable (TLS optionnel). Les détails
d'architecture, de stockage, de mémoire et de tests sont dans [`doc/`](doc/).

## Compilation

Depuis la racine du workspace Zephyr :

```sh
cd /home/jsc/zephyrproject/Heimdall
../.venv/bin/west build -b nucleo_h753zi -d build .
```

La version affichée par la page est définie dans
[`src/version.h`](src/version.h). Recompiler après toute modification de
`HEIMDALL_VERSION`.

## Programmation de la carte

Brancher la carte en USB, puis exécuter depuis la racine du projet :

```sh
../.venv/bin/west flash -d build
```

## Tests

Les tests Ztest sont exécutés avec Twister sur le simulateur hôte `native_sim`.
Ils ne nécessitent pas la carte :

```sh
../.venv/bin/west twister -T tests -p native_sim -O build/twister-out
```

Pour les rapports de couverture ligne/branche, installer `gcovr` dans
l'environnement Python du workspace s'il n'y est pas déjà (`../.venv/bin/pip
install gcovr`), puis lancer :

```sh
PATH="../.venv/bin:$PATH" ../.venv/bin/west twister -T tests -p native_sim \
  -O build/twister-coverage --coverage --coverage-tool gcovr \
  --coverage-formats html,xml --gcov-tool gcov --coverage-basedir "$PWD"
```

Rapport HTML : `build/twister-coverage/coverage/index.html`.
Les suites et limites des métriques sont détaillées dans
[`doc/tests.md`](doc/tests.md).

## Documentation détaillée

- [Conception et composants](doc/conception.md)
- [Guide d'utilisation MQTT](doc/utilisation-mqtt.md)
- [Mappage mémoire et persistance](doc/memoire.md)
- [Tests unitaires et couverture](doc/tests.md)
