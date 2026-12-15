# Heimdall

Application Zephyr pour la carte **NUCLEO-H753ZI**. Le bouton utilisateur
(`sw0`) est l'entrée discrète et la LED LD1 (`led0`) est la sortie discrète.
Une page web permet de consulter l'état du bouton et de commander la LED.

## Compilation

Depuis la racine du workspace Zephyr :

```sh
cd /home/jsc/zephyrproject/Heimdall
../.venv/bin/west build -b nucleo_h753zi -d build .
```

## Programmation de la carte

Connecter la carte en USB puis exécuter :

```sh
../.venv/bin/west flash -d build
```

La lecture de l'entrée et la mise à jour de la sortie sont effectuées toutes les
50 ms pour l'entrée et chaque seconde dans la page web. La sortie reste sous le
contrôle de la page web et démarre à l'état inactif.

## Accès à la page web

Brancher le port Ethernet de la carte à un réseau fournissant une adresse par
DHCP. L'adresse IPv4 attribuée et l'URL à ouvrir sont affichées sur la console
série (115200 bauds). La page interroge `/api/state` pour actualiser les états
et envoie les commandes de sortie à `/api/output`.

Le serveur HTTP n'inclut pas d'authentification ni de chiffrement : ne le
connecter qu'à un réseau de confiance. Les aliases `sw0` et `led0` sont définis
par le devicetree de la carte et pourront être remplacés par des GPIO externes
lorsque le câblage des E/S discrètes sera défini.
