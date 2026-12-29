# Tests unitaires et couverture

Le projet utilise **Ztest** pour les assertions et **Twister** pour découvrir,
compiler et exécuter les suites sur `native_sim`. Le fonctionnement est
équivalent à une suite xUnit, avec un exécutable Zephyr pour chaque application
de test.

## Suites

### `tests/unit`

- Tests du parseur JSON IPv4 : DHCP, configuration statique complète, champs
  manquants, mode inconnu, adresse invalide et masque non contigu.
- Tests MQTT : valeurs par défaut, contraintes de configuration TLS/QoS et
  périodes, conservation des secrets laissés vides et validation des commandes
  booléennes JSON.
- Tests du module `device_name` : nom par défaut, restauration, validation,
  sauvegarde et conservation de l'ancien état si la sauvegarde échoue.
- Les fonctions de stockage sont simulées avec **FFF** pour isoler les
  transitions d'état du nom.

### `tests/storage`

- Tests de l'adaptateur de stockage réel avec **ZMS** et la flash simulée
  `native_sim`.
- Vérifie les valeurs absentes, la sauvegarde/relecture du nom et du réseau,
  la validation du nom, le remontage de ZMS et des centaines de mises à jour
  d'une même clé. Vérifie également la sauvegarde/restauration d'une
  configuration MQTT, y compris les champs TLS et QoS.
- La partition simulée est effacée avant chaque test pour rendre les cas
  indépendants.

Le client MQTT sur broker réel (avec et sans TLS), l'interface HTTP complète,
le GPIO réel, Ethernet et le comportement de la carte après coupure
d'alimentation restent à valider sur matériel. La flash simulée ne remplace pas
ces essais.

## Exécution

Depuis la racine du projet :

```sh
../.venv/bin/west twister -T tests -p native_sim -O build/twister-out
```

Pour produire les rapports avec GCC hôte et gcovr :

```sh
PATH="../.venv/bin:$PATH" ../.venv/bin/west twister -T tests -p native_sim \
  -O build/twister-coverage --coverage --coverage-tool gcovr \
  --coverage-formats html,xml --gcov-tool gcov --coverage-basedir "$PWD"
```

Le rapport HTML détaillé est écrit dans
`build/twister-coverage/coverage/index.html`; le rapport XML est dans
`build/twister-coverage/coverage/coverage.xml`. Twister utilise le GCC/GCOV
hôte pour `native_sim`. Installer gcovr dans l'environnement Python du
workspace si nécessaire :

```sh
../.venv/bin/pip install gcovr
```

Les métriques standard comprennent la couverture des lignes et des branches
GCOV. La couverture des tests eux-mêmes est exclue par Twister; le rapport
représente seulement le code de production effectivement compilé dans ces
deux suites (configuration réseau, nom et stockage), pas encore tous les
modules de l'application. À l'exécution vérifiée lors de cette implémentation,
la couverture de ce sous-ensemble était de **79,5 % des lignes** et **63,3 %
des branches**; ces valeurs seront recalculées à chaque exécution des tests.

## Limites MC/DC

La couverture ligne/branche n'est pas MC/DC. Le GCC hôte du workspace
(13.3) ne fournit pas l'instrumentation MC/DC native; GCC 14 ou plus récent
est nécessaire, avec les options d'instrumentation de conditions et le GCOV
correspondant. La configuration Twister ci-dessus ne prétend donc pas produire
un rapport MC/DC. Les critères MC/DC devront être configurés et validés
séparément après la mise à niveau du toolchain hôte.
