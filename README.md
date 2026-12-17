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

La lecture de l'entrée est effectuée toutes les 50 ms et la page web actualise
les états chaque seconde. La sortie reste sous le contrôle de la page web et
démarre à l'état inactif.

## Accès à la page web

Brancher le port Ethernet de la carte à un réseau. Au démarrage, la carte
demande une adresse par DHCP. L'adresse IPv4 obtenue et l'URL à ouvrir sont
affichées sur la console série (115200 bauds). La page interroge `/api/state`
pour actualiser les E/S et envoie les commandes de sortie à `/api/output`.

La section **Réseau Ethernet** de la page permet de passer entre DHCP et une
configuration statique. En statique, saisir l'adresse IP, le masque et la
passerelle. L'application du changement redémarre brièvement le serveur HTTP;
la page tente de rejoindre la nouvelle adresse statique. Lors d'un retour à
DHCP, consulter la console série pour connaître l'adresse attribuée.

Le choix réseau est appliqué en mémoire et n'est pas conservé après un
redémarrage : l'appareil démarre toujours en DHCP.

Le serveur HTTP n'inclut pas d'authentification ni de chiffrement : ne le
connecter qu'à un réseau de confiance. Les aliases `sw0` et `led0` sont définis
par le devicetree de la carte et pourront être remplacés par des GPIO externes
lorsque le câblage des E/S discrètes sera défini.
