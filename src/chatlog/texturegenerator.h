#ifndef TEXTUREGENERATOR_H
#define TEXTUREGENERATOR_H

#include <QString>
#include <QPixmap>
#include <QMap>

struct TextureInfo {
    QString name;
    QString category;
    QString description;
};

class TextureGenerator
{
public:
    static TextureGenerator& instance();

    // Get all texture names organized by category
    QMap<QString, QStringList> getTexturesByCategory() const;

    // Get texture pixmap by name (generates on demand, caches)
    QPixmap getTexture(const QString& name, const QSize& size = QSize(128, 128));

    // Get texture file path (generates PNG to temp dir if needed)
    QString getTexturePath(const QString& name);

    // Get all texture info
    QList<TextureInfo> getAllTextures() const;

private:
    TextureGenerator();
    void initTextures();

    QMap<QString, TextureInfo> m_textures;
    QMap<QString, QPixmap> m_cache;
    QString m_cacheDir;

    // Individual texture generators
    QPixmap genCarbonFiber(int w, int h);
    QPixmap genCheckerboard(int w, int h);
    QPixmap genDiagonalGrid(int w, int h);
    QPixmap genCrossGrid(int w, int h);
    QPixmap genDenseDots(int w, int h);
    QPixmap genLargeDots(int w, int h);
    QPixmap genVerticalStripes(int w, int h);
    QPixmap genHorizontalStripes(int w, int h);
    QPixmap genThickDiagonal(int w, int h);
    QPixmap genHerringbone(int w, int h);
    QPixmap genHexagon(int w, int h);
    QPixmap genDiamondGrid(int w, int h);
    QPixmap genTriangleGrid(int w, int h);
    QPixmap genWaveLines(int w, int h);
    QPixmap genCircles(int w, int h);
    QPixmap genTargetCircles(int w, int h);
    QPixmap genCrossStitch(int w, int h);
    QPixmap genWeavePattern(int w, int h);
    QPixmap genPhoneGrid(int w, int h);
    QPixmap genBrickWall(int w, int h);
    QPixmap genAsanoha(int w, int h);
    QPixmap genStarPattern(int w, int h);
    QPixmap genIndianFlower(int w, int h);
    QPixmap genMoroccanTile(int w, int h);
    QPixmap genDamascus(int w, int h);
    QPixmap genPaisley(int w, int h);
    QPixmap genSeigaiha(int w, int h);
    QPixmap genFishScale(int w, int h);
    QPixmap genFloralTile(int w, int h);
    QPixmap genChineseKnot(int w, int h);
    QPixmap genStripedPlaid(int w, int h);
    QPixmap genFlowerDots(int w, int h);
    QPixmap genLeafPattern(int w, int h);
    QPixmap genCrescent(int w, int h);
    QPixmap genRoundedSquare(int w, int h);
    QPixmap genDiamondDots(int w, int h);
    QPixmap genDenseStars(int w, int h);
    QPixmap genSparseStars(int w, int h);
    QPixmap genOceanWaves(int w, int h);
    QPixmap genCloudPattern(int w, int h);
    QPixmap genCheckerDots(int w, int h);
    QPixmap genConcrete(int w, int h);
    QPixmap genWoodGrain(int w, int h);
    QPixmap genCementBrick(int w, int h);
    QPixmap genRainbowPlaid(int w, int h);
    QPixmap genMarble(int w, int h);
    QPixmap genNebula(int w, int h);
    QPixmap genAuroraBand(int w, int h);
};

#endif // TEXTUREGENERATOR_H
