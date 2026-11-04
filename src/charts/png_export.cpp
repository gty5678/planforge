#include "png_export.h"
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QSaveFile>
#include <QtEndian>
#include <zlib.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace {
void write(QIODevice &file,const QByteArray &bytes){if(file.write(bytes)!=bytes.size())throw std::runtime_error("无法写入 PNG 文件");}
QByteArray integer(quint32 value){QByteArray bytes(4,Qt::Uninitialized);qToBigEndian(value,reinterpret_cast<uchar*>(bytes.data()));return bytes;}
void chunk(QIODevice &file,const QByteArray &type,const QByteArray &bytes) {
    write(file,integer(quint32(bytes.size())));write(file,type);write(file,bytes);
    auto crc=crc32(0,reinterpret_cast<const Bytef*>(type.constData()),uInt(type.size()));crc=crc32(crc,reinterpret_cast<const Bytef*>(bytes.constData()),uInt(bytes.size()));write(file,integer(quint32(crc)));
}
struct Compressor {
    z_stream stream{};
    Compressor(){if(deflateInit(&stream,6)!=Z_OK)throw std::runtime_error("无法初始化 PNG 压缩");}
    ~Compressor(){deflateEnd(&stream);}
    void feed(QIODevice &file,const QByteArray &bytes,bool finish=false) {
        stream.next_in=reinterpret_cast<Bytef*>(const_cast<char*>(bytes.constData()));stream.avail_in=uInt(bytes.size());
        std::array<char,65536> buffer{};int status;
        do{stream.next_out=reinterpret_cast<Bytef*>(buffer.data());stream.avail_out=uInt(buffer.size());status=deflate(&stream,finish?Z_FINISH:Z_NO_FLUSH);if(status!=Z_OK && status!=Z_STREAM_END)throw std::runtime_error("PNG 压缩失败");auto count=buffer.size()-stream.avail_out;if(count)chunk(file,"IDAT",QByteArray(buffer.data(),qsizetype(count)));}while(stream.avail_in || (finish && status!=Z_STREAM_END));
    }
};
}
void exportChartPng(const QString &path,QSize size,const std::function<void(QPainter&,QRect)> &paint) {
    if(size.width()<=0 || size.height()<=0 || size.width()>60000)throw std::invalid_argument("图片尺寸无效或过宽，请缩小横向比例");
    if(!QDir().mkpath(QFileInfo(path).absolutePath()))throw std::runtime_error("无法创建导出目录");QSaveFile file(path);if(!file.open(QIODevice::WriteOnly))throw std::runtime_error(file.errorString().toStdString());
    write(file,QByteArray::fromHex("89504e470d0a1a0a"));QByteArray header=integer(quint32(size.width()))+integer(quint32(size.height()));header.append(QByteArray::fromHex("0806000000"));chunk(file,"IHDR",header);Compressor compressor;
    const int stripHeight=std::max(1,std::min(128,16*1024*1024/(size.width()*4)));
    for(int top=0;top<size.height();top+=stripHeight){int height=std::min(stripHeight,size.height()-top);QImage image(size.width(),height,QImage::Format_RGBA8888);if(image.isNull())throw std::runtime_error("无法创建导出图片条带");image.fill(Qt::white);QPainter painter(&image);painter.translate(0,-top);paint(painter,QRect(0,top,size.width(),height));painter.end();QByteArray scanline(size.width()*4+1,Qt::Uninitialized);scanline[0]=0;for(int row=0;row<height;++row){std::memcpy(scanline.data()+1,image.constScanLine(row),size_t(size.width())*4);compressor.feed(file,scanline);}}
    compressor.feed(file,{},true);chunk(file,"IEND",{});if(!file.commit())throw std::runtime_error(file.errorString().toStdString());
}
