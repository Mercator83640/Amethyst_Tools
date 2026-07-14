#-------------------------------------------------
# LiconicSuite — projet englobant
#
# Regroupe les deux applications LiCONiC dans un seul
# workspace Qt Creator / build qmake commun :
#   - LiconicController : pilotage matériel réel (RS-232)
#   - LiconicSimulator  : simulation logicielle sans matériel
#
# Les deux restent des exécutables indépendants ; ce fichier
# sert uniquement de "chef d'orchestre" de build.
#-------------------------------------------------

TEMPLATE = subdirs

SUBDIRS = \
    LiconicController \
    LiconicSimulator

# Pas de dépendance de build entre les deux (indépendants),
# mais on force un ordre de compilation stable et reproductible.
CONFIG += ordered

LiconicController.subdir = LiconicController
LiconicSimulator.subdir  = LiconicSimulator
