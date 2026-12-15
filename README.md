# Heimdall

Application Zephyr pour la carte **NUCLEO-H753ZI**. Le bouton utilisateur
(`sw0`) sert d'entrée discrète et commande la LED LD1 (`led0`), utilisée comme
sortie discrète.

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
50 ms. Les aliases `sw0` et `led0` sont définis par le devicetree de la carte;
ils pourront être remplacés par des GPIO externes lorsque le câblage des E/S
discrètes sera défini.
