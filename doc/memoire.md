# Mappage mémoire et stockage non volatile

## Flash de la NUCLEO-H753ZI

La carte STM32H753ZI dispose de 2 Mio de flash interne. Les régions et
partitions pertinentes sont :

| Région | Adresse de début | Taille | Usage |
| --- | ---: | ---: | --- |
| `boot_partition` | `0x08000000` | 128 Kio | Partition de démarrage de la carte |
| `slot0_partition` | `0x08020000` | 256 Kio | Emplacement image 0 défini par la carte |
| `slot1_partition` | `0x08060000` | 384 Kio | Emplacement image 1 défini par la carte |
| `storage_partition` | `0x080C0000` | 256 Kio | Données persistantes ZMS |
| Flash restante | `0x08100000` | 1 Mio | Non utilisée par ces partitions |

L'image de cette application autonome est limitée par
`CONFIG_FLASH_LOAD_SIZE=0xC0000` à `0x08000000`–`0x080BFFFF`; elle ne chevauche
donc pas `storage_partition`. Les noms boot/slot sont la disposition standard
du devicetree; cette application n'active pas MCUboot et démarre à
`0x08000000`.

Le lien utilise la SRAM principale à partir de `0x24000000` (512 Kio). Les
autres régions RAM du STM32H753ZI ne sont pas réservées par le script de lien
courant.

## Zone ZMS

Le stockage non volatile est la partition fixe `storage_partition`, d'offset
`0x000C0000` et de taille 256 Kio. Sur ce microcontrôleur, les effacements se
font par secteurs de 128 Kio. NVS Zephyr limite son secteur à 64 Kio; ZMS est
donc utilisé pour respecter la géométrie d'effacement du matériel.

La partition contient deux secteurs d'effacement de 128 Kio. ZMS utilise les
deux secteurs pour son journal et sa collecte des données obsolètes. Les
écritures sont ajoutées au journal; la rotation et la collecte permettent de
réutiliser les secteurs au lieu d'écrire toujours au même emplacement. Ce
mécanisme répartit les cycles d'effacement entre les secteurs configurés, sans
promettre une usure parfaitement uniforme ni remplacer les limites de durée de
vie spécifiées par le fabricant du flash.

| Identifiant ZMS | Donnée |
| ---: | --- |
| `1` | Nom de l'appareil, chaîne terminée par NUL |
| `2` | Configuration réseau binaire versionnée : mode, IPv4, masque, passerelle |
| `3` | Configuration MQTT versionnée : hôte, port, identité, secrets, topics, QoS, temporisations, TLS et certificat CA |

L'enregistrement MQTT contient le mot de passe et le certificat CA en clair.
TLS protège le transport réseau, mais ne chiffre pas ces données au repos.
L'accès physique à la flash permet donc leur lecture; ne pas considérer ZMS
comme un coffre de secrets.

Un premier montage sur flash vierge initialise automatiquement les métadonnées.
La validation du nom et du réseau est effectuée avant la sauvegarde; la lecture
rejette une valeur absente, tronquée ou au format incompatible.
La configuration MQTT est également validée à l'enregistrement et sa version
de format est vérifiée à la lecture. Les valeurs sont mises à jour comme des
enregistrements ZMS; la journalisation/rotation ZMS réutilise les secteurs pour
les changements répétés, plutôt que d'effacer une zone fixe à chaque écriture.

## Flash simulée des tests

Les tests de stockage s'exécutent sur `native_sim` et utilisent le devicetree
simulé de Zephyr, qui comporte une partition `storage_partition` de 16 Kio avec
des pages d'effacement de 4 Kio. Cette géométrie permet de tester l'intégration
ZMS et sa rotation rapidement sur l'hôte; elle ne reproduit pas la taille des
secteurs de la flash réelle.
