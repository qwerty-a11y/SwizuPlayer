#!/usr/bin/env python3
"""Apply the distance-field glyph-cache resize fix to a qtdeclarative source tree."""
import pathlib, sys

target = pathlib.Path(sys.argv[1]) / 'src/quick/scenegraph/qsgrhidistancefieldglyphcache.cpp'
text = target.read_text()
signature = 'void QSGRhiDistanceFieldGlyphCache::resizeTexture(TextureInfo *texInfo, int width, int height)'
start = text.find(signature)
if start < 0:
    raise SystemExit('resizeTexture not found; unsupported qtdeclarative source')
brace = text.find('{', start)
depth = 0
end = brace
while end < len(text):
    if text[end] == '{': depth += 1
    elif text[end] == '}':
        depth -= 1
        if depth == 0:
            break
    end += 1
if depth != 0:
    raise SystemExit('unbalanced braces in resizeTexture')
new_func = '''void QSGRhiDistanceFieldGlyphCache::resizeTexture(TextureInfo *texInfo, int width, int height)
{
    const int oldWidth = texInfo->size.width();
    const int oldHeight = texInfo->size.height();
    if (width <= oldWidth && height <= oldHeight)
        return;

    const int maxSize = maxTextureSize();
    auto grow = [maxSize](int oldValue, int requested) {
        if (requested <= oldValue)
            return oldValue;
        int p = 128;
        while (p < requested && p < maxSize)
            p <<= 1;
        return p > maxSize ? maxSize : p;
    };
    const int newWidth = grow(oldWidth, width);
    const int newHeight = grow(oldHeight, height);
    if (newWidth == oldWidth && newHeight == oldHeight)
        return;

    QRhiTexture *oldTexture = texInfo->texture;

    if (useTextureResizeWorkaround()) {
        createTexture(texInfo, newWidth, newHeight);
        if (!texInfo->texture) {
            if (oldTexture) {
                updateRhiTexture(oldTexture, nullptr, QSize());
                m_rc->deferredReleaseGlyphCacheTexture(oldTexture);
            }
            return;
        }
        if (!oldTexture)
            return;
        updateRhiTexture(oldTexture, texInfo->texture, texInfo->size);
        QRhiResourceUpdateBatch *resourceUpdates = m_rc->glyphCacheResourceUpdates();
        QRhiTextureSubresourceUploadDescription subresDesc(texInfo->image.constBits(),
                                                           oldWidth * oldHeight);
        subresDesc.setSourceSize(QSize(oldWidth, oldHeight));
        resourceUpdates->uploadTexture(texInfo->texture, QRhiTextureUploadEntry(0, 0, subresDesc));
        texInfo->image = texInfo->image.copy(0, 0, newWidth, newHeight);
        m_rc->deferredReleaseGlyphCacheTexture(oldTexture);
        return;
    }

    QRhiTexture *newTexture = m_rhi->newTexture(QRhiTexture::RED_OR_ALPHA8,
                                                QSize(newWidth, newHeight), 1,
                                                QRhiTexture::UsedAsTransferSource);
    if (!newTexture->create()) {
        qWarning("Failed to create distance field glyph cache");
        delete newTexture;
        return;
    }
    texInfo->texture = newTexture;
    texInfo->size = QSize(newWidth, newHeight);

    QRhiResourceUpdateBatch *resourceUpdates = m_rc->glyphCacheResourceUpdates();
    if (!oldTexture) {
        QByteArray zeroBuf(newWidth * newHeight, 0);
        QRhiTextureSubresourceUploadDescription subresDesc(zeroBuf.constData(), zeroBuf.size());
        subresDesc.setSourceSize(QSize(newWidth, newHeight));
        resourceUpdates->uploadTexture(newTexture, QRhiTextureUploadEntry(0, 0, subresDesc));
        return;
    }

    updateRhiTexture(oldTexture, newTexture, texInfo->size);
    resourceUpdates->copyTexture(newTexture, oldTexture);
    if (newWidth > oldWidth && oldHeight > 0) {
        const int w = newWidth - oldWidth;
        QByteArray zeros(w * oldHeight, 0);
        QRhiTextureSubresourceUploadDescription subresDesc(zeros.constData(), zeros.size());
        subresDesc.setSourceSize(QSize(w, oldHeight));
        subresDesc.setDestinationTopLeft(QPoint(oldWidth, 0));
        resourceUpdates->uploadTexture(newTexture, QRhiTextureUploadEntry(0, 0, subresDesc));
    }
    if (newHeight > oldHeight) {
        const int h = newHeight - oldHeight;
        QByteArray zeros(newWidth * h, 0);
        QRhiTextureSubresourceUploadDescription subresDesc(zeros.constData(), zeros.size());
        subresDesc.setSourceSize(QSize(newWidth, h));
        subresDesc.setDestinationTopLeft(QPoint(0, oldHeight));
        resourceUpdates->uploadTexture(newTexture, QRhiTextureUploadEntry(0, 0, subresDesc));
    }
    m_rc->deferredReleaseGlyphCacheTexture(oldTexture);
}'''
target.write_text(text[:start] + new_func + text[end + 1:])
print(f'patched {target}')