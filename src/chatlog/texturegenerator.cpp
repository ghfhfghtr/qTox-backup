#include "texturegenerator.h"
#include <QPainter>
#include <QPainterPath>
#include <QDir>
#include <QCoreApplication>
#include <QtMath>

TextureGenerator& TextureGenerator::instance()
{
    static TextureGenerator inst;
    return inst;
}

TextureGenerator::TextureGenerator()
{
    m_cacheDir = QDir::tempPath() + QStringLiteral("/qtox_textures");
    QDir().mkpath(m_cacheDir);
    initTextures();
}

void TextureGenerator::initTextures()
{
    // === 经典纹理 ===
    m_textures["碳纤维编织"] = {"碳纤维编织", "经典纹理", "科技感方格交错"};
    m_textures["棋盘格"] = {"棋盘格", "经典纹理", "经典黑白棋盘"};
    m_textures["斜线网格"] = {"斜线网格", "经典纹理", "45度交叉细线"};
    m_textures["十字网格"] = {"十字网格", "经典纹理", "正交网格线"};
    m_textures["密点阵"] = {"密点阵", "经典纹理", "密集小圆点"};
    m_textures["大点阵"] = {"大点阵", "经典纹理", "较大圆点"};
    m_textures["竖条纹"] = {"竖条纹", "经典纹理", "垂直细线"};
    m_textures["横条纹"] = {"横条纹", "经典纹理", "水平细线"};
    m_textures["粗斜纹"] = {"粗斜纹", "经典纹理", "45度粗斜线"};
    m_textures["人字纹"] = {"人字纹", "经典纹理", "V形编织纹"};

    // === 几何图案 ===
    m_textures["蜂窝六边形"] = {"蜂窝六边形", "几何图案", "六角形蜂窝网格"};
    m_textures["菱形格"] = {"菱形格", "几何图案", "菱形重复排列"};
    m_textures["三角网格"] = {"三角网格", "几何图案", "等边三角形"};
    m_textures["波浪线"] = {"波浪线", "几何图案", "水平波浪线"};
    m_textures["圆环"] = {"圆环", "几何图案", "空心圆圈排列"};
    m_textures["同心圆靶心"] = {"同心圆靶心", "几何图案", "双圈靶心图案"};
    m_textures["十字绣"] = {"十字绣", "几何图案", "小十字装饰"};
    m_textures["编织纹"] = {"编织纹", "几何图案", "交叉编织条纹"};
    m_textures["电话格"] = {"电话格", "几何图案", "大格子方块"};
    m_textures["砖墙交错"] = {"砖墙交错", "几何图案", "交错砖块纹理"};

    // === 艺术花纹 ===
    m_textures["麻叶纹"] = {"麻叶纹", "艺术花纹", "日式连续纹样"};
    m_textures["星形"] = {"星形", "艺术花纹", "六角星排列"};
    m_textures["印度花纹"] = {"印度花纹", "艺术花纹", "曼陀罗风"};
    m_textures["摩洛哥花砖"] = {"摩洛哥花砖", "艺术花纹", "异域风情"};
    m_textures["大马士革花纹"] = {"大马士革花纹", "艺术花纹", "欧式古典"};
    m_textures["佩斯利腰果"] = {"佩斯利腰果", "艺术花纹", "波西米亚风"};
    m_textures["青海波"] = {"青海波", "艺术花纹", "日式波浪纹"};
    m_textures["鳞片"] = {"鳞片", "艺术花纹", "鱼鳞层叠"};
    m_textures["瓷砖花纹"] = {"瓷砖花纹", "艺术花纹", "对称花瓣瓷砖"};
    m_textures["中国结"] = {"中国结", "艺术花纹", "传统方胜结"};

    // === 创意图案 ===
    m_textures["条纹方格"] = {"条纹方格", "创意图案", "横竖条纹交叉"};
    m_textures["花朵"] = {"花朵", "创意图案", "五瓣小花排列"};
    m_textures["叶子"] = {"叶子", "创意图案", "树叶脉络纹理"};
    m_textures["月牙"] = {"月牙", "创意图案", "月牙弯弯排列"};
    m_textures["圆角方块"] = {"圆角方块", "创意图案", "圆角矩形排列"};
    m_textures["钻石"] = {"钻石", "创意图案", "菱形钻石排列"};
    m_textures["星空密集"] = {"星空密集", "创意图案", "密集星点散布"};
    m_textures["星空稀疏"] = {"星空稀疏", "创意图案", "稀疏大星点"};
    m_textures["海浪"] = {"海浪", "创意图案", "多层海浪线"};
    m_textures["云朵"] = {"云朵", "创意图案", "圆弧云朵图案"};

    // === 质感纹理 ===
    m_textures["棋盘圆点"] = {"棋盘圆点", "质感纹理", "方格内嵌圆点"};
    m_textures["混凝土"] = {"混凝土", "质感纹理", "粗糙混凝土质感"};
    m_textures["木纹"] = {"木纹", "质感纹理", "水平木板纹理"};
    m_textures["水泥砖"] = {"水泥砖", "质感纹理", "大块水泥砖拼接"};
    m_textures["彩虹格"] = {"彩虹格", "质感纹理", "彩色方格棋盘"};
    m_textures["大理石纹"] = {"大理石纹", "质感纹理", "天然大理石纹路"};
    m_textures["星云"] = {"星云", "质感纹理", "紫蓝星云旋涡"};
    m_textures["极光带"] = {"极光带", "质感纹理", "极光光带横跨"};
}

QMap<QString, QStringList> TextureGenerator::getTexturesByCategory() const
{
    QMap<QString, QStringList> result;
    for (auto it = m_textures.constBegin(); it != m_textures.constEnd(); ++it) {
        result[it.value().category].append(it.key());
    }
    return result;
}

QList<TextureInfo> TextureGenerator::getAllTextures() const
{
    QList<TextureInfo> result;
    for (auto it = m_textures.constBegin(); it != m_textures.constEnd(); ++it) {
        result.append(it.value());
    }
    return result;
}

QPixmap TextureGenerator::getTexture(const QString& name, const QSize& size)
{
    if (m_cache.contains(name)) {
        return m_cache[name];
    }

    int w = size.width();
    int h = size.height();
    QPixmap pix(w, h);
    pix.fill(Qt::transparent);

    // Map name to generator
    if (name == "碳纤维编织") pix = genCarbonFiber(w, h);
    else if (name == "棋盘格") pix = genCheckerboard(w, h);
    else if (name == "斜线网格") pix = genDiagonalGrid(w, h);
    else if (name == "十字网格") pix = genCrossGrid(w, h);
    else if (name == "密点阵") pix = genDenseDots(w, h);
    else if (name == "大点阵") pix = genLargeDots(w, h);
    else if (name == "竖条纹") pix = genVerticalStripes(w, h);
    else if (name == "横条纹") pix = genHorizontalStripes(w, h);
    else if (name == "粗斜纹") pix = genThickDiagonal(w, h);
    else if (name == "人字纹") pix = genHerringbone(w, h);
    else if (name == "蜂窝六边形") pix = genHexagon(w, h);
    else if (name == "菱形格") pix = genDiamondGrid(w, h);
    else if (name == "三角网格") pix = genTriangleGrid(w, h);
    else if (name == "波浪线") pix = genWaveLines(w, h);
    else if (name == "圆环") pix = genCircles(w, h);
    else if (name == "同心圆靶心") pix = genTargetCircles(w, h);
    else if (name == "十字绣") pix = genCrossStitch(w, h);
    else if (name == "编织纹") pix = genWeavePattern(w, h);
    else if (name == "电话格") pix = genPhoneGrid(w, h);
    else if (name == "砖墙交错") pix = genBrickWall(w, h);
    else if (name == "麻叶纹") pix = genAsanoha(w, h);
    else if (name == "星形") pix = genStarPattern(w, h);
    else if (name == "印度花纹") pix = genIndianFlower(w, h);
    else if (name == "摩洛哥花砖") pix = genMoroccanTile(w, h);
    else if (name == "大马士革花纹") pix = genDamascus(w, h);
    else if (name == "佩斯利腰果") pix = genPaisley(w, h);
    else if (name == "青海波") pix = genSeigaiha(w, h);
    else if (name == "鳞片") pix = genFishScale(w, h);
    else if (name == "瓷砖花纹") pix = genFloralTile(w, h);
    else if (name == "中国结") pix = genChineseKnot(w, h);
    else if (name == "条纹方格") pix = genStripedPlaid(w, h);
    else if (name == "花朵") pix = genFlowerDots(w, h);
    else if (name == "叶子") pix = genLeafPattern(w, h);
    else if (name == "月牙") pix = genCrescent(w, h);
    else if (name == "圆角方块") pix = genRoundedSquare(w, h);
    else if (name == "钻石") pix = genDiamondDots(w, h);
    else if (name == "星空密集") pix = genDenseStars(w, h);
    else if (name == "星空稀疏") pix = genSparseStars(w, h);
    else if (name == "海浪") pix = genOceanWaves(w, h);
    else if (name == "云朵") pix = genCloudPattern(w, h);
    else if (name == "棋盘圆点") pix = genCheckerDots(w, h);
    else if (name == "混凝土") pix = genConcrete(w, h);
    else if (name == "木纹") pix = genWoodGrain(w, h);
    else if (name == "水泥砖") pix = genCementBrick(w, h);
    else if (name == "彩虹格") pix = genRainbowPlaid(w, h);
    else if (name == "大理石纹") pix = genMarble(w, h);
    else if (name == "星云") pix = genNebula(w, h);
    else if (name == "极光带") pix = genAuroraBand(w, h);

    m_cache[name] = pix;
    return pix;
}

QString TextureGenerator::getTexturePath(const QString& name)
{
    QString fileName = m_cacheDir + QStringLiteral("/%1.png").arg(name);
    if (QFile::exists(fileName)) {
        return fileName;
    }
    QPixmap pix = getTexture(name, QSize(256, 256));
    if (!pix.isNull()) {
        pix.save(fileName, "PNG");
    }
    return fileName;
}

// ==================== 经典纹理 ====================

QPixmap TextureGenerator::genCarbonFiber(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, false);
    QPen pen(QColor(42, 42, 64));
    pen.setWidthF(0);
    p.setPen(pen);
    for (int y = 0; y < h; y += 10) {
        for (int x = 0; x < w; x += 10) {
            bool even = ((x / 10 + y / 10) % 2 == 0);
            if (even) {
                p.fillRect(x, y, 5, 5, QColor(42, 42, 64));
                p.fillRect(x + 5, y + 5, 5, 5, QColor(42, 42, 64));
            }
        }
    }
    return pix;
}

QPixmap TextureGenerator::genCheckerboard(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    for (int y = 0; y < h; y += 20) {
        for (int x = 0; x < w; x += 20) {
            bool even = ((x / 20 + y / 20) % 2 == 0);
            if (even) {
                p.fillRect(x, y, 20, 20, QColor(42, 42, 68));
            }
        }
    }
    return pix;
}

QPixmap TextureGenerator::genDiagonalGrid(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 140, 200, 40), 1));
    for (int i = -h; i < w + h; i += 16) {
        p.drawLine(i, 0, i + h, h);
        p.drawLine(i, 0, i - h, h);
    }
    return pix;
}

QPixmap TextureGenerator::genCrossGrid(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 160, 200, 35), 1));
    for (int x = 0; x < w; x += 20) {
        p.drawLine(x, 0, x, h);
    }
    for (int y = 0; y < h; y += 20) {
        p.drawLine(0, y, w, y);
    }
    return pix;
}

QPixmap TextureGenerator::genDenseDots(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(120, 180, 220, 50));
    for (int y = 0; y < h; y += 12) {
        for (int x = 0; x < w; x += 12) {
            p.drawEllipse(QPoint(x, y), 1, 1);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genLargeDots(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(120, 180, 220, 55));
    for (int y = 0; y < h; y += 24) {
        for (int x = 0; x < w; x += 24) {
            p.drawEllipse(QPoint(x, y), 2, 2);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genVerticalStripes(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 150, 200, 45), 2));
    for (int x = 0; x < w; x += 12) {
        p.drawLine(x, 0, x, h);
    }
    return pix;
}

QPixmap TextureGenerator::genHorizontalStripes(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 150, 200, 45), 2));
    for (int y = 0; y < h; y += 12) {
        p.drawLine(0, y, w, y);
    }
    return pix;
}

QPixmap TextureGenerator::genThickDiagonal(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 150, 200, 50), 4));
    for (int i = -h; i < w + h; i += 16) {
        p.drawLine(i, 0, i + h, h);
    }
    return pix;
}

QPixmap TextureGenerator::genHerringbone(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 150, 200, 50), 1.5));
    for (int y = 0; y < h; y += 16) {
        for (int x = 0; x < w; x += 32) {
            p.drawLine(x, y + 16, x + 16, y);
            p.drawLine(x + 16, y, x + 32, y + 16);
        }
    }
    return pix;
}

// ==================== 几何图案 ====================

QPixmap TextureGenerator::genHexagon(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(100, 140, 200, 40), 1));
    p.setBrush(Qt::NoBrush);
    int r = 20;
    double hDist = r * 1.732;
    double vDist = r * 1.5;
    for (int row = -1; row < h / vDist + 2; row++) {
        for (int col = -1; col < w / hDist + 2; col++) {
            double cx = col * hDist;
            double cy = row * vDist;
            if (col % 2 != 0) cy += vDist / 2;
            QPolygonF hex;
            for (int i = 0; i < 6; i++) {
                double angle = M_PI / 3 * i + M_PI / 6;
                hex << QPointF(cx + r * cos(angle), cy + r * sin(angle));
            }
            p.drawPolygon(hex);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genDiamondGrid(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 150, 200, 50), 1.5));
    int s = 24;
    for (int y = -s; y < h + s; y += s) {
        for (int x = -s; x < w + s; x += s) {
            QPolygon poly;
            poly << QPoint(x, y - s/2) << QPoint(x + s/2, y)
                 << QPoint(x, y + s/2) << QPoint(x - s/2, y);
            p.drawPolygon(poly);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genTriangleGrid(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 150, 200, 40), 1));
    int s = 30;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            bool up = ((x / s + y / s) % 2 == 0);
            if (up) {
                p.drawLine(x, y, x + s/2, y - s);
                p.drawLine(x + s/2, y - s, x + s, y);
                p.drawLine(x + s, y, x, y);
            } else {
                p.drawLine(x, y, x + s/2, y + s);
                p.drawLine(x + s/2, y + s, x + s, y);
                p.drawLine(x + s, y, x, y);
            }
        }
    }
    return pix;
}

QPixmap TextureGenerator::genWaveLines(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(100, 160, 220, 70), 2));
    for (int y = 10; y < h; y += 20) {
        QPainterPath path;
        path.moveTo(0, y);
        for (int x = 0; x <= w; x += 4) {
            double dy = qSin((double)x / 20.0) * 5;
            path.lineTo(x, y + dy);
        }
        p.drawPath(path);
    }
    return pix;
}

QPixmap TextureGenerator::genCircles(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(100, 160, 220, 60));
    for (int y = 0; y < h; y += 20) {
        for (int x = 0; x < w; x += 20) {
            p.drawEllipse(QPoint(x, y), 3, 3);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genTargetCircles(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(100, 160, 220, 55), 1));
    p.setBrush(Qt::NoBrush);
    for (int y = 0; y < h; y += 24) {
        for (int x = 0; x < w; x += 24) {
            p.drawEllipse(QPoint(x, y), 3, 3);
            p.drawEllipse(QPoint(x, y), 7, 7);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genCrossStitch(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 160, 220, 50), 1));
    for (int y = 0; y < h; y += 16) {
        for (int x = 0; x < w; x += 16) {
            p.drawLine(x, y, x + 6, y + 6);
            p.drawLine(x + 6, y, x, y + 6);
        }
    }
    p.setBrush(QColor(200, 160, 100, 70));
    p.setPen(Qt::NoPen);
    for (int y = 8; y < h; y += 16) {
        for (int x = 8; x < w; x += 16) {
            p.drawEllipse(QPoint(x, y), 1, 1);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genWeavePattern(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 150, 200, 50), 1));
    int s = 16;
    for (int y = 0; y < h; y += s) {
        for (int x = 0; x < w; x += s) {
            int phase = ((x / s) + (y / s)) % 4;
            if (phase == 0) {
                p.drawLine(x, y, x + s, y + s);
            } else if (phase == 1) {
                p.drawLine(x + s, y, x, y + s);
            } else if (phase == 2) {
                p.drawLine(x, y + s/2, x + s, y + s/2);
            } else {
                p.drawLine(x + s/2, y, x + s/2, y + s);
            }
        }
    }
    return pix;
}

QPixmap TextureGenerator::genPhoneGrid(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 160, 220, 45), 1));
    for (int x = 0; x < w; x += 32) {
        p.drawLine(x, 0, x, h);
    }
    for (int y = 0; y < h; y += 32) {
        p.drawLine(0, y, w, y);
    }
    return pix;
}

QPixmap TextureGenerator::genBrickWall(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 150, 200, 40), 1));
    int bw = 40, bh = 20;
    for (int row = 0; row < h / bh + 2; row++) {
        int offset = (row % 2) * bw / 2;
        for (int col = -1; col < w / bw + 2; col++) {
            int x = col * bw + offset;
            int y = row * bh;
            p.drawRect(x, y, bw, bh);
        }
    }
    return pix;
}

// ==================== 艺术花纹 ====================

QPixmap TextureGenerator::genAsanoha(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(200, 180, 150, 50), 0.8));
    int s = 20;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            p.drawLine(x, y, x, y + s);
            p.drawLine(x, y, x - s/2, y + s);
            p.drawLine(x, y, x + s/2, y + s);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genStarPattern(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(200, 160, 100, 55), 1));
    int s = 30;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            double cx = x, cy = y;
            for (int i = 0; i < 6; i++) {
                double a1 = M_PI / 3 * i;
                double a2 = M_PI / 3 * (i + 2);
                p.drawLine(QPointF(cx + 10 * cos(a1), cy + 10 * sin(a1)),
                           QPointF(cx + 10 * cos(a2), cy + 10 * sin(a2)));
            }
        }
    }
    return pix;
}

QPixmap TextureGenerator::genIndianFlower(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(200, 120, 160, 65), 1));
    p.setBrush(Qt::NoBrush);
    int s = 30;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            p.drawEllipse(QPoint(x, y), 4, 4);
            for (int i = 0; i < 8; i++) {
                double a = M_PI / 4 * i;
                p.drawLine(QPointF(x + 4 * cos(a), y + 4 * sin(a)),
                           QPointF(x + 10 * cos(a), y + 10 * sin(a)));
            }
        }
    }
    return pix;
}

QPixmap TextureGenerator::genMoroccanTile(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(200, 180, 100, 55), 1));
    p.setBrush(Qt::NoBrush);
    int s = 28;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            // Diamond
            QPolygon poly;
            poly << QPoint(x, y - s/2) << QPoint(x + s/2, y)
                 << QPoint(x, y + s/2) << QPoint(x - s/2, y);
            p.drawPolygon(poly);
            // Center dot
            p.setBrush(QColor(200, 180, 100, 55));
            p.drawEllipse(QPoint(x, y), 2, 2);
            p.setBrush(Qt::NoBrush);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genDamascus(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 21, 32));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(180, 120, 160, 55), 1));
    p.setBrush(Qt::NoBrush);
    int s = 40;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            QPainterPath path;
            path.moveTo(x, y - s/2);
            path.cubicTo(x + s/3, y - s/4, x + s/3, y + s/4, x, y + s/2);
            path.cubicTo(x - s/3, y + s/4, x - s/3, y - s/4, x, y - s/2);
            p.drawPath(path);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genPaisley(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 21, 32));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(200, 150, 180, 55), 1));
    p.setBrush(Qt::NoBrush);
    int s = 48;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            QPainterPath path;
            path.moveTo(x, y - 12);
            path.cubicTo(x + 10, y - 10, x + 8, y + 8, x, y + 12);
            path.cubicTo(x - 6, y + 6, x - 6, y - 6, x, y - 12);
            p.drawPath(path);
            p.drawEllipse(QPoint(x + 2, y - 4), 2, 2);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genSeigaiha(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(100, 150, 200, 65), 1.5));
    p.setBrush(Qt::NoBrush);
    int r = 15;
    for (int row = 0; row < h / r + 3; row++) {
        for (int col = -1; col < w / r + 3; col++) {
            double cx = col * r * 2 + (row % 2 ? r : 0);
            double cy = row * r;
            for (int k = 1; k <= 3; k++) {
                p.drawArc(QRectF(cx - r * k, cy - r * k, r * k * 2, r * k * 2),
                          200 * 16, 140 * 16);
            }
        }
    }
    return pix;
}

QPixmap TextureGenerator::genFishScale(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(100, 180, 150, 60), 1));
    p.setBrush(Qt::NoBrush);
    int r = 15;
    for (int row = 0; row < h / r + 3; row++) {
        for (int col = -1; col < w / r + 3; col++) {
            double cx = col * r * 2 + (row % 2 ? r : 0);
            double cy = row * r * 1.5;
            p.drawEllipse(QPointF(cx, cy), r, r);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genFloralTile(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(200, 150, 100, 65), 1));
    p.setBrush(QColor(200, 150, 100, 35));
    int s = 32;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            // 4 petals
            for (int i = 0; i < 4; i++) {
                double a = M_PI / 2 * i;
                QPainterPath petal;
                petal.moveTo(x, y);
                petal.cubicTo(x + 6 * cos(a - 0.4), y + 6 * sin(a - 0.4),
                              x + 10 * cos(a - 0.2), y + 10 * sin(a - 0.2),
                              x + 8 * cos(a), y + 8 * sin(a));
                petal.cubicTo(x + 10 * cos(a + 0.2), y + 10 * sin(a + 0.2),
                              x + 6 * cos(a + 0.4), y + 6 * sin(a + 0.4),
                              x, y);
                p.drawPath(petal);
            }
            p.drawEllipse(QPoint(x, y), 2, 2);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genChineseKnot(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(200, 80, 80, 65), 1.5));
    p.setBrush(Qt::NoBrush);
    int s = 20;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            p.drawRect(x + 2, y + 2, s - 4, s - 4);
            p.drawLine(x + s/2, y + 2, x + s/2, y + s - 2);
            p.drawLine(x + 2, y + s/2, x + s - 2, y + s/2);
        }
    }
    return pix;
}

// ==================== 创意图案 ====================

QPixmap TextureGenerator::genStripedPlaid(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 160, 220, 40), 2));
    for (int x = 0; x < w; x += 10) p.drawLine(x, 0, x, h);
    for (int y = 0; y < h; y += 10) p.drawLine(0, y, w, y);
    p.setPen(QPen(QColor(100, 160, 220, 25), 4));
    for (int x = 0; x < w; x += 40) p.drawLine(x, 0, x, h);
    for (int y = 0; y < h; y += 40) p.drawLine(0, y, w, y);
    return pix;
}

QPixmap TextureGenerator::genFlowerDots(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    int s = 30;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            // 5 petals
            p.setBrush(QColor(200, 120, 160, 70));
            for (int i = 0; i < 5; i++) {
                double a = M_PI * 2 / 5 * i - M_PI / 2;
                p.drawEllipse(QPointF(x + 5 * cos(a), y + 5 * sin(a)), 3, 3);
            }
            // Center
            p.setBrush(QColor(200, 180, 100, 80));
            p.drawEllipse(QPoint(x, y), 2, 2);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genLeafPattern(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(80, 160, 100, 60), 1));
    p.setBrush(Qt::NoBrush);
    int s = 25;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            QPainterPath leaf;
            leaf.moveTo(x, y);
            leaf.cubicTo(x + 5, y - 8, x + 10, y - 3, x + 8, y + 3);
            leaf.cubicTo(x + 6, y + 7, x + 2, y + 5, x, y);
            p.drawPath(leaf);
            p.drawLine(x, y, x + 8, y);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genCrescent(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(200, 200, 120, 60));
    int s = 24;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            p.drawEllipse(QPointF(x, y), 5, 5);
            p.setBrush(QColor(26, 26, 46));
            p.drawEllipse(QPointF(x + 2, y - 1), 5, 5);
            p.setBrush(QColor(200, 200, 120, 60));
        }
    }
    return pix;
}

QPixmap TextureGenerator::genRoundedSquare(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(100, 160, 220, 50), 1));
    p.setBrush(Qt::NoBrush);
    int s = 24;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            p.drawRoundedRect(x + 2, y + 2, s - 4, s - 4, 4, 4);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genDiamondDots(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(100, 160, 220, 55), 1.5));
    p.setBrush(Qt::NoBrush);
    int s = 20;
    for (int y = 0; y < h + s; y += s) {
        for (int x = 0; x < w + s; x += s) {
            QPolygon poly;
            poly << QPoint(x, y - s/3) << QPoint(x + s/3, y)
                 << QPoint(x, y + s/3) << QPoint(x - s/3, y);
            p.drawPolygon(poly);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genDenseStars(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(10, 10, 26));
    QPainter p(&pix);
    p.setPen(Qt::NoPen);
    // Seed-based simple random for deterministic output
    for (int y = 2; y < h; y += 8) {
        for (int x = 2; x < w; x += 8) {
            int hash = (x * 7919 + y * 104729) % 100;
            if (hash < 30) {
                int alpha = 40 + (hash % 60);
                int size = 1;
                p.setBrush(QColor(255, 255, 255, alpha));
                p.drawEllipse(QPoint(x, y), size, size);
            }
        }
    }
    // A few brighter stars
    p.setBrush(QColor(180, 200, 255, 120));
    p.drawEllipse(QPoint(w/4, h/3), 2, 2);
    p.drawEllipse(QPoint(w*3/4, h*2/3), 2, 2);
    p.drawEllipse(QPoint(w/2, h/5), 1, 1);
    return pix;
}

QPixmap TextureGenerator::genSparseStars(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(10, 10, 26));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    struct Star { int x, y, s, a; };
    Star stars[] = {
        {20,15,2,130}, {60,45,1,80}, {90,25,2,110}, {35,70,1,60},
        {75,80,2,100}, {10,50,1,70}, {50,10,1,90}, {85,55,2,120},
        {40,40,1,50}, {70,20,2,100}, {25,85,1,65}, {95,75,1,85}
    };
    for (auto& s : stars) {
        int sx = s.x * w / 100;
        int sy = s.y * h / 100;
        p.setBrush(QColor(200, 220, 255, s.a));
        p.drawEllipse(QPoint(sx, sy), s.s, s.s);
    }
    return pix;
}

QPixmap TextureGenerator::genOceanWaves(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(10, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    for (int wave = 0; wave < 3; wave++) {
        int alpha = 80 - wave * 20;
        p.setPen(QPen(QColor(100, 180, 220, alpha), 2));
        int yOff = 15 + wave * 20;
        for (int y = yOff; y < h; y += 40) {
            QPainterPath path;
            path.moveTo(0, y);
            for (int x = 0; x <= w; x += 2) {
                double dy = qSin((double)x / 25.0 + wave * 1.5) * 6;
                path.lineTo(x, y + dy);
            }
            p.drawPath(path);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genCloudPattern(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(200, 200, 255, 30));
    p.drawEllipse(QPointF(w * 0.25, h * 0.3), 25, 15);
    p.drawEllipse(QPointF(w * 0.35, h * 0.28), 20, 12);
    p.drawEllipse(QPointF(w * 0.75, h * 0.7), 30, 18);
    p.drawEllipse(QPointF(w * 0.85, h * 0.68), 22, 13);
    p.setBrush(QColor(200, 200, 255, 20));
    p.drawEllipse(QPointF(w * 0.5, h * 0.55), 35, 20);
    return pix;
}

// ==================== 质感纹理 ====================

QPixmap TextureGenerator::genCheckerDots(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    // Checker
    for (int y = 0; y < h; y += 20) {
        for (int x = 0; x < w; x += 20) {
            if (((x/20 + y/20) % 2) == 0) {
                p.fillRect(x, y, 20, 20, QColor(36, 36, 60));
            }
        }
    }
    // Dots
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(200, 160, 100, 60));
    for (int y = 10; y < h; y += 20) {
        for (int x = 10; x < w; x += 20) {
            p.drawEllipse(QPoint(x, y), 2, 2);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genConcrete(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(30, 30, 46));
    QPainter p(&pix);
    // Noise-like texture using small rectangles
    for (int y = 0; y < h; y += 4) {
        for (int x = 0; x < w; x += 4) {
            int hash = (x * 3571 + y * 7919) % 100;
            int v = 20 + hash % 30;
            p.fillRect(x, y, 4, 4, QColor(v, v, v + 10, 40));
        }
    }
    // Some lighter patches
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(100, 100, 120, 25));
    p.drawEllipse(QPointF(w * 0.3, h * 0.4), 30, 20);
    p.drawEllipse(QPointF(w * 0.7, h * 0.6), 25, 18);
    return pix;
}

QPixmap TextureGenerator::genWoodGrain(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(150, 120, 80, 35), 1));
    for (int y = 0; y < h; y += 4) {
        double offset = qSin((double)y / 15.0) * 3;
        p.drawLine(0, y + offset, w, y + offset);
    }
    // Knots
    p.setPen(QPen(QColor(150, 120, 80, 25), 1));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(w * 0.3, h * 0.4), 8, 6);
    p.drawEllipse(QPointF(w * 0.7, h * 0.7), 6, 5);
    return pix;
}

QPixmap TextureGenerator::genCementBrick(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(30, 30, 46));
    QPainter p(&pix);
    p.setPen(QPen(QColor(80, 80, 100, 50), 1));
    int bw = 60, bh = 30;
    for (int row = 0; row < h / bh + 2; row++) {
        int offset = (row % 2) * bw / 2;
        for (int col = -1; col < w / bw + 2; col++) {
            p.drawRect(col * bw + offset, row * bh, bw, bh);
        }
    }
    return pix;
}

QPixmap TextureGenerator::genRainbowPlaid(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    QColor colors[] = {
        QColor(100, 150, 200, 30), QColor(200, 100, 120, 25),
        QColor(100, 200, 150, 25), QColor(200, 180, 100, 25)
    };
    int s = 20;
    for (int y = 0; y < h; y += s) {
        for (int x = 0; x < w; x += s) {
            int ci = ((x / s) + (y / s)) % 4;
            p.fillRect(x, y, s, s, colors[ci]);
        }
    }
    p.setPen(QPen(QColor(100, 160, 220, 30), 1));
    for (int x = 0; x < w; x += s) p.drawLine(x, 0, x, h);
    for (int y = 0; y < h; y += s) p.drawLine(0, y, w, y);
    return pix;
}

QPixmap TextureGenerator::genMarble(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(26, 26, 46));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(150, 120, 180, 45));
    p.drawEllipse(QPointF(w * 0.2, h * 0.5), 60, 40);
    p.setBrush(QColor(120, 100, 150, 35));
    p.drawEllipse(QPointF(w * 0.8, h * 0.2), 50, 35);
    p.setBrush(QColor(140, 110, 170, 30));
    p.drawEllipse(QPointF(w * 0.5, h * 0.8), 55, 38);
    // Veins
    p.setPen(QPen(QColor(160, 140, 200, 35), 0.8));
    QPainterPath v1;
    v1.moveTo(0, h * 0.3);
    v1.cubicTo(w * 0.3, h * 0.2, w * 0.6, h * 0.5, w, h * 0.4);
    p.drawPath(v1);
    QPainterPath v2;
    v2.moveTo(0, h * 0.7);
    v2.cubicTo(w * 0.4, h * 0.6, w * 0.7, h * 0.8, w, h * 0.65);
    p.drawPath(v2);
    return pix;
}

QPixmap TextureGenerator::genNebula(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(10, 10, 26));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(80, 40, 140, 70));
    p.drawEllipse(QPointF(w * 0.3, h * 0.4), 50, 40);
    p.setBrush(QColor(40, 80, 160, 60));
    p.drawEllipse(QPointF(w * 0.7, h * 0.6), 45, 35);
    p.setBrush(QColor(100, 60, 180, 45));
    p.drawEllipse(QPointF(w * 0.5, h * 0.3), 55, 45);
    // Stars
    p.setBrush(QColor(255, 255, 255, 80));
    p.drawEllipse(QPoint(w * 0.15, h * 0.2), 1, 1);
    p.drawEllipse(QPoint(w * 0.85, h * 0.15), 1, 1);
    p.drawEllipse(QPoint(w * 0.6, h * 0.8), 1, 1);
    return pix;
}

QPixmap TextureGenerator::genAuroraBand(int w, int h)
{
    QPixmap pix(w, h);
    pix.fill(QColor(10, 10, 26));
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    // Aurora bands
    for (int i = 0; i < 5; i++) {
        int yCenter = h * (0.2 + i * 0.08);
        int alpha = 30 - i * 4;
        QColor c = (i % 2 == 0)
            ? QColor(0, 180 + i * 10, 120, alpha)
            : QColor(80, 120, 200, alpha);
        p.setBrush(c);
        QPainterPath band;
        band.moveTo(0, yCenter);
        for (int x = 0; x <= w; x += 4) {
            double dy = qSin((double)x / 40.0 + i * 0.8) * 15;
            band.lineTo(x, yCenter + dy);
        }
        band.lineTo(w, yCenter + 30);
        for (int x = w; x >= 0; x -= 4) {
            double dy = qSin((double)x / 40.0 + i * 0.8 + 1) * 10;
            band.lineTo(x, yCenter + 30 + dy);
        }
        band.closeSubpath();
        p.drawPath(band);
    }
    return pix;
}
