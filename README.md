# Heimdall

Application Zephyr pour la carte **NUCLEO-H753ZI**. Le bouton utilisateur
(`sw0`) est l'entrée discrète et la LED LD1 (`led0`) est la sortie discrète.
Une page web permet de consulter l'état du bouton, de commander la LED, de
configurer le nom de l'appareil et de modifier les paramètres IPv4.

## Compilation

Depuis la racine du workspace Zephyr :

```sh
cd /home/jsc/zephyrproject/Heimdall
../.venv/bin/west build -b nucleo_h753zi -d build .
```

## Organisation du code

- `src/main.c` orchestre l'initialisation et la boucle principale.
- `src/io.c` / `src/io.h` gèrent les GPIO et leur état.
- `src/network.c` / `src/network.h` gèrent DHCP, IPv4 statique et les changements
  réseau asynchrones.
- `src/storage.c` / `src/storage.h` encapsulent ZMS et la persistance du nom et
  de la configuration réseau.
- `src/web.c` / `src/web.h` contiennent la page embarquée et les routes HTTP.
- `src/app_settings.h` définit le modèle partagé des paramètres réseau.

## Programmation de la carte

Connecter la carte en USB puis exécuter :

```sh
../.venv/bin/west flash -d build
```

La lecture de l'entrée est effectuée toutes les 50 ms et la page web actualise
les états chaque seconde. La sortie reste sous le contrôle de la page web et
démarre à l'état inactif.

## Version, nom et configuration conservée

Le numéro de version affiché sur la page est fourni par
[`src/version.h`](src/version.h), via la chaîne `HEIMDALL_VERSION`, injectée
dans la page au moment de la compilation. Mettre à jour cette chaîne puis
recompiler pour changer la version affichée.

Le champ **Nom** accepte de 1 à 32 octets UTF-8 et enregistre la valeur dans le
stockage non volatile ZMS. Le nom par défaut est `Heimdall`. La
configuration réseau (DHCP ou IPv4 statique, adresse, masque et passerelle)
est également sauvegardée et restaurée au démarrage. Un changement réseau
n'est conservé qu'après son application effective. Un premier démarrage sur
une zone ZMS vierge l'initialise automatiquement. ZMS est utilisé plutôt que
NVS car le flash de cette carte s'efface par secteurs de 128 Kio, au-delà de la
limite de 64 Kio par secteur du NVS Zephyr.

Les routes HTTP correspondantes sont :

| Méthode | Route | Fonction |
| --- | --- | --- |
| `GET` | `/api/name` | Lire le nom |
| `POST` | `/api/name/config` | Sauvegarder le nom, corps JSON `{"name":"..."}` |
| `GET` | `/api/network` | Lire la configuration réseau |
| `POST` | `/api/network/config` | Appliquer et sauvegarder le réseau |

## Mappage mémoire

La NUCLEO-H753ZI dispose de 2 Mio de flash interne et de 512 Kio de SRAM
principale. Le devicetree de la carte définit les régions flash ci-dessous
(adresses absolues) :

| Région | Adresse de début | Taille | Usage |
| --- | ---: | ---: | --- |
| `boot_partition` | `0x08000000` | 128 Kio | Partition de démarrage définie par la carte |
| `slot0_partition` | `0x08020000` | 256 Kio | Emplacement image 0 défini par la carte |
| `slot1_partition` | `0x08060000` | 384 Kio | Emplacement image 1 défini par la carte |
| `storage_partition` | `0x080C0000` | 256 Kio | Données persistantes ZMS |
| Flash restante | `0x08100000` | 1 Mio | Non utilisée par ces partitions |

Pour cette application autonome, le lien de l'image est limité à
`0x08000000`–`0x080BFFFF` (`CONFIG_FLASH_LOAD_SIZE=0xC0000`) afin de ne pas
chevaucher la partition de stockage. Les noms boot/slot du devicetree décrivent la
disposition standard de la carte; cette application n'active pas MCUboot et
démarre à `0x08000000`.

ZMS utilise `storage_partition`, à l'offset `0x000C0000` dans la flash et à
l'adresse absolue `0x080C0000`. Cette région de 256 Kio contient deux secteurs
de 128 Kio, correspondant à la granularité d'effacement du flash; ZMS utilise
les deux secteurs pour la rotation et la récupération. Les identifiants ZMS `1`
et `2` stockent respectivement le nom et la configuration réseau.

Le lien Zephyr utilise la SRAM principale à partir de `0x24000000`, sur 512 Kio.
Les autres régions RAM du STM32H753ZI (ITCM, DTCM et SRAM1–SRAM4) ne sont pas
réservées à cette application par le script de lien courant.

## Accès à la page web

Brancher le port Ethernet de la carte à un réseau. Au démarrage, la carte
applique la configuration réseau sauvegardée (DHCP par défaut). L'adresse IPv4
obtenue et l'URL à ouvrir sont affichées sur la console série (115200 bauds).
La page interroge `/api/state` pour actualiser les E/S et envoie les commandes
de sortie à `/api/output`.

La section **Réseau Ethernet** de la page permet de passer entre DHCP et une
configuration statique. En statique, saisir l'adresse IP, le masque et la
passerelle. L'application du changement redémarre brièvement le serveur HTTP;
la page tente de rejoindre la nouvelle adresse statique. Lors d'un retour à
DHCP, consulter la console série pour connaître l'adresse attribuée.

Le serveur HTTP n'inclut pas d'authentification ni de chiffrement : ne le
connecter qu'à un réseau de confiance. Les aliases `sw0` et `led0` sont définis
par le devicetree de la carte et pourront être remplacés par des GPIO externes
lorsque le câblage des E/S discrètes sera défini.
