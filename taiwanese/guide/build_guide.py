#!/usr/bin/env python3
"""Build the guide's figures and PDF. Needs pandoc, matplotlib, reportlab and Pillow.

Normally: python3 taiwanese/guide/build_guide.py
--pdf-python selects another interpreter with ReportLab if the plot environment differs.
"""
from __future__ import annotations
import argparse
import hashlib
import html
import json
import os
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
SOURCE = HERE.parent / 'SOLVER_IMPLEMENTATION_GUIDE.md'
BUILD = HERE / '.build'
PDF = HERE / 'Taiwanese_Solver_Implementation_Guide.pdf'

def walk(value):
    if isinstance(value, dict):
        yield value
        for child in value.values():
            yield from walk(child)
    elif isinstance(value, list):
        for child in value:
            yield from walk(child)

def prepare():
    os.environ.setdefault('MPLCONFIGDIR', str(BUILD / 'matplotlib'))
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    from matplotlib.font_manager import FontProperties
    from matplotlib.mathtext import math_to_image
    from matplotlib.ticker import FuncFormatter
    from PIL import Image
    BUILD.mkdir(parents=True, exist_ok=True)
    figures = HERE / 'figures'
    figures.mkdir(exist_ok=True)
    plt.rcParams.update({'font.family': 'DejaVu Sans', 'font.size': 10.5,
                         'axes.spines.top': False, 'axes.spines.right': False,
                         'axes.labelcolor': '#334155', 'text.color': '#172033',
                         'axes.titleweight': 'bold', 'savefig.facecolor': 'white'})
    blue, teal = '#2563a6', '#087f8c'
    fig, axes = plt.subplots(1, 2, figsize=(8.3, 3.5), layout='constrained')
    axes[0].bar(['Natural', 'Two jokers'], [5191913376/2**30, 6140107584/2**30], color=[blue,teal], width=.55)
    axes[0].set(ylabel='GiB', title='Resident learning rows', ylim=(0,7))
    for i,v in enumerate([5191913376/2**30,6140107584/2**30]): axes[0].text(i,v+.15,f'{v:.3f}',ha='center')
    bars=axes[1].bar(['Natural\nimplemented','Two jokers\nprojected'], [48073336/2**20,56852912/2**20], color=[blue,'white'], edgecolor=[blue,teal], width=.55, linewidth=1.5)
    bars[1].set_hatch('///')
    axes[1].set(ylabel='MiB', title='Compact policy payload', ylim=(0,67))
    for i,v in enumerate([48073336/2**20,56852912/2**20]): axes[1].text(i,v+1.5,f'{v:.2f}',ha='center')
    for ax in axes: ax.grid(axis='y',alpha=.15); ax.set_axisbelow(True)
    for suffix in ['png','svg']: fig.savefig(figures/f'storage.{suffix}',dpi=220)
    plt.close(fig)
    bench=ROOT/'taiwanese/experiments/joker-evaluator-2026-12-13'
    a=json.loads((bench/'threads-1.json').read_text()); b=json.loads((bench/'threads-4.json').read_text())
    values1=[a['native_full_deals_per_second']]+[c['full_deals_per_second'] for c in a['cases']]
    values4=[b['native_full_deals_per_second']]+[c['full_deals_per_second'] for c in b['cases']]
    fig,ax=plt.subplots(figsize=(8.3,3.9),layout='constrained'); x=list(range(5)); width=.36
    ax.bar([i-width/2 for i in x],values1,width,label='1 thread',color=blue)
    ax.bar([i+width/2 for i in x],values4,width,label='4 threads',color=teal)
    ax.set_xticks(x,['Natural\nbaseline','No jokers\nvariant','One joker\nin hero','Two jokers\nin hero','54-card\nmix'])
    ax.set(ylabel='Complete deals / second', title='Local evaluator and scoring throughput',ylim=(0,100000))
    ax.yaxis.set_major_formatter(FuncFormatter(lambda n,_:f'{n/1000:.0f}k'))
    ax.grid(axis='y',alpha=.15);ax.set_axisbelow(True);ax.legend(frameon=False,loc='upper right')
    for i,(v1,v4) in enumerate(zip(values1,values4)):
        ax.text(i-width/2,v1+1300,f'{v1/1000:.1f}k',ha='center',fontsize=8)
        ax.text(i+width/2,v4+1300,f'{v4/1000:.1f}k',ha='center',fontsize=8)
    for suffix in ['png','svg']:fig.savefig(figures/f'joker-throughput.{suffix}',dpi=220)
    plt.close(fig)
    measurements={'source_snapshot':'8cd0e35','date':'2026-12-13','resident_bytes':{'natural':5191913376,'joker':6140107584},'compact_bytes':{'natural_implemented':48073336,'joker_projected_only':56852912},'evaluator_benchmark':{'source':'../experiments/joker-evaluator-2026-12-13/','threads_1':a,'threads_4':b},'illustrative_extrapolation':{'one_billion_gain_approximate_user_report':.25,'four_billion_gain_user_report':.07867643327,'requires_comparable_probes':True,'power_exponent':.8339623170216898,'target_001_total_iterations':47452904517,'square_root_alternative_total_iterations':247599246084},'limitations':['No full joker solve performed.','Cluster observations in the guide are user-reported, with incomplete settings.','Projected joker browser payload is not an implemented export.','Measured response gains are lower bounds, not certification.']}
    (HERE/'measurements.json').write_text(json.dumps(measurements,indent=2)+'\n')
    ast=json.loads(subprocess.check_output(['pandoc',str(SOURCE),'-f','markdown','-t','json'],text=True))
    cache={}
    for node in walk(ast):
        if node.get('t')!='Math':continue
        kind,tex=node['c'];tex=' '.join(tex.split());key=kind['t']+'|'+tex
        if key in cache:continue
        dest=BUILD/('math-'+hashlib.sha256(key.encode()).hexdigest()[:18]+'.png')
        math_to_image('$'+tex+'$',str(dest),prop=FontProperties(size=12.8 if kind['t']=='DisplayMath' else 10.2),dpi=240,format='png',color='#172033')
        w,h=Image.open(dest).size
        cache[key]={'path':str(dest),'width':w*72/240,'height':h*72/240}
    fonts=Path(matplotlib.get_data_path())/'fonts/ttf'
    metadata={'ast':ast,'math':cache,'fonts':str(fonts)}
    (BUILD/'prepared.json').write_text(json.dumps(metadata))

def render():
    from reportlab.pdfbase import pdfmetrics
    from reportlab.pdfbase.ttfonts import TTFont
    from reportlab.lib import colors
    from reportlab.lib.enums import TA_CENTER,TA_LEFT
    from reportlab.lib.pagesizes import A4
    from reportlab.lib.styles import getSampleStyleSheet,ParagraphStyle
    from reportlab.platypus import BaseDocTemplate,PageTemplate,Frame,Paragraph,Spacer,PageBreak,Image,LongTable,TableStyle,Preformatted,KeepTogether
    from reportlab.platypus.tableofcontents import TableOfContents
    from PIL import Image as PILImage
    metadata=json.loads((BUILD/'prepared.json').read_text());ast=metadata['ast'];math=metadata['math'];fontdir=Path(metadata['fonts'])
    for name,file in [('Body','DejaVuSerif.ttf'),('BodyBold','DejaVuSerif-Bold.ttf'),('BodyItalic','DejaVuSerif-Italic.ttf'),('Sans','DejaVuSans.ttf'),('SansBold','DejaVuSans-Bold.ttf'),('Mono','DejaVuSansMono.ttf')]:pdfmetrics.registerFont(TTFont(name,str(fontdir/file)))
    pdfmetrics.registerFontFamily('Body',normal='Body',bold='BodyBold',italic='BodyItalic',boldItalic='BodyBold')
    pdfmetrics.registerFontFamily('Sans',normal='Sans',bold='SansBold',italic='Sans',boldItalic='SansBold')
    pdfmetrics.registerFontFamily('Mono',normal='Mono',bold='Mono',italic='Mono',boldItalic='Mono')
    width,height=A4;left=49;right=49;usable=width-left-right
    styles=getSampleStyleSheet()
    styles.add(ParagraphStyle('Text',fontName='Body',fontSize=10.1,leading=14.8,spaceAfter=8,textColor=colors.HexColor('#172033'),splitLongWords=True))
    styles.add(ParagraphStyle('SmallText',parent=styles['Text'],fontName='Sans',fontSize=8.2,leading=11.5,spaceAfter=4))
    styles.add(ParagraphStyle('H1Guide',fontName='SansBold',fontSize=20,leading=26,textColor=colors.HexColor('#0f575b'),spaceAfter=18,keepWithNext=True))
    styles.add(ParagraphStyle('H2Guide',fontName='SansBold',fontSize=13.1,leading=18,textColor=colors.HexColor('#173743'),spaceBefore=13,spaceAfter=7,keepWithNext=True))
    styles.add(ParagraphStyle('CodeGuide',fontName='Mono',fontSize=7.6,leading=10.5,backColor=colors.HexColor('#f2f5f7'),borderPadding=9,spaceBefore=5,spaceAfter=12))
    styles.add(ParagraphStyle('CaptionGuide',fontName='Sans',fontSize=8.3,leading=12,textColor=colors.HexColor('#526174'),spaceBefore=4,spaceAfter=12))
    styles.add(ParagraphStyle('TableGuide',fontName='Sans',fontSize=8.05,leading=11.3,textColor=colors.HexColor('#172033'),splitLongWords=True))
    styles.add(ParagraphStyle('TableHeadGuide',parent=styles['TableGuide'],fontName='SansBold',textColor=colors.white))
    styles.add(ParagraphStyle('TOCGuide',fontName='Sans',fontSize=9.2,leading=14,spaceBefore=0.5,textColor=colors.HexColor('#173743')))
    def escape(s):return html.escape(str(s),quote=False)
    def math_item(kind,tex,inline=True):
        key=kind['t']+'|'+' '.join(tex.split());item=math[key];w=item['width'];h=item['height']
        if inline:
            scale=min(1,14/max(h,1));return f'<img src="{item["path"]}" width="{w*scale:.3f}" height="{h*scale:.3f}" valign="middle"/>'
        scale=min(1,(usable-20)/max(w,1));return Image(item['path'],w*scale,h*scale,hAlign='CENTER')
    def inline(nodes):
        out=[]
        for n in nodes:
            t=n['t'];c=n.get('c')
            if t=='Str':out.append(escape(c))
            elif t in ['Space','SoftBreak']:out.append(' ')
            elif t=='LineBreak':out.append('<br/>')
            elif t=='Code':out.append('<font name="Mono" size="8.2">'+escape(c[1])+'</font>')
            elif t=='Strong':out.append('<b>'+inline(c)+'</b>')
            elif t=='Emph':out.append('<i>'+inline(c)+'</i>')
            elif t=='Math':out.append(math_item(*c))
            elif t=='Link':
                label=inline(c[1]);url=c[2][0]
                out.append(f'<link href="{html.escape(url,quote=True)}" color="#146b7c">{label}</link>' if url.startswith(('https://','http://')) else label)
            elif t=='Quoted':out.append('&quot;'+inline(c[1])+'&quot;')
            elif t=='Span':out.append(inline(c[1]))
            elif t=='Superscript':out.append('<super>'+inline(c)+'</super>')
            else:raise ValueError('Unsupported inline '+t)
        return ''.join(out)
    def plain(nodes):
        return ''.join(n['c'] if n['t']=='Str' else ' ' if n['t'] in ['Space','SoftBreak'] else n['c'][1] if n['t']=='Code' else plain(n.get('c',[])) if n['t'] in ['Strong','Emph'] else '' for n in nodes)
    class Doc(BaseDocTemplate):
        def afterFlowable(self,flowable):
            if hasattr(flowable,'guide_heading'):
                title,anchor=flowable.guide_heading;self.canv.bookmarkPage(anchor);self.canv.addOutlineEntry(title,anchor,0,False);self.notify('TOCEntry',(0,title,self.page,anchor))
    def page(canvas,doc):
        canvas.saveState();canvas.setFont('Sans',8);canvas.setFillColor(colors.HexColor('#667584'))
        if doc.page>1:
            canvas.drawString(left,height-28,'TAIWANESE POKER SOLVER | IMPLEMENTATION GUIDE')
            canvas.setStrokeColor(colors.HexColor('#dbe4e8'));canvas.line(left,height-36,width-right,height-36)
        canvas.drawString(left,25,'Source 8cd0e35 | 13 December 2026')
        canvas.drawRightString(width-right,25,str(doc.page));canvas.restoreState()
    doc=Doc(str(PDF),pagesize=A4,leftMargin=left,rightMargin=right,topMargin=53,bottomMargin=44,title='Building the Taiwanese Poker Solver',author='PokerCFR project',allowSplitting=True)
    frame=Frame(left,44,usable,height-97,leftPadding=0,rightPadding=0,topPadding=0,bottomPadding=0)
    doc.addPageTemplates([PageTemplate(id='Guide',frames=[frame],onPage=page)])
    story=[]
    title_style=ParagraphStyle('Cover',fontName='SansBold',fontSize=33,leading=41,textColor=colors.HexColor('#0f575b'),spaceAfter=22)
    sub_style=ParagraphStyle('SubCover',fontName='Body',fontSize=16,leading=23,textColor=colors.HexColor('#334155'),spaceAfter=22)
    story.extend([Spacer(1,65),Paragraph('IMPLEMENTATION CASE STUDY',styles['SmallText']),Spacer(1,17),Paragraph('Building the<br/>Taiwanese Poker Solver',title_style),Paragraph('Algorithms, engineering decisions,<br/>measurements, and a reproducible<br/>implementation path',sub_style),Paragraph('13 December 2026',styles['Text']),Spacer(1,26)])
    note=Paragraph('<b>Scope</b><br/>Natural-card solver and compact browser strategy; exact joker evaluation and native full-solve preparation. No full joker solve had been launched at this snapshot. Measured response gains are not equilibrium certificates.',styles['Text'])
    box=LongTable([[note]],colWidths=[usable]);box.setStyle(TableStyle([('BACKGROUND',(0,0),(-1,-1),colors.HexColor('#edf7f4')),('BOX',(0,0),(-1,-1),.7,colors.HexColor('#b9d8d1')),('LEFTPADDING',(0,0),(-1,-1),15),('RIGHTPADDING',(0,0),(-1,-1),15),('TOPPADDING',(0,0),(-1,-1),13),('BOTTOMPADDING',(0,0),(-1,-1),9)]));story.append(box)
    story.extend([Spacer(1,25),Paragraph('For developers who want to build their own arrangement-game solver. Includes the equations, storage geometry, pseudocode, failure modes, recorded experiments, source map and evidence ledger.',styles['Text']),PageBreak(),Paragraph('Contents',styles['H1Guide'])])
    toc=TableOfContents();toc.levelStyles=[styles['TOCGuide']];story.extend([toc,PageBreak()])
    first=True
    def blocks(nodes,indent=0,number=None):
        nonlocal first
        result=[]
        for n in nodes:
            t=n['t'];c=n.get('c')
            if t=='Header':
                level,attr,text=c
                if level==1:
                    if not first:result.append(Spacer(1,16))
                    first=False
                p=Paragraph(inline(text),styles['H1Guide' if level==1 else 'H2Guide'])
                if level==1:p.guide_heading=(plain(text),attr[0])
                result.append(p)
            elif t in ['Para','Plain']:
                if len(c)==1 and c[0]['t']=='Math' and c[0]['c'][0]['t']=='DisplayMath':result.extend([Spacer(1,4),math_item(*c[0]['c'],inline=False),Spacer(1,12)])
                elif len(c)==1 and c[0]['t']=='Image':
                    image=c[0]['c'];path=SOURCE.parent/image[2][0];im=PILImage.open(path);w,h=im.size;result.extend([Image(str(path),usable,h*usable/w),Paragraph(inline(image[1]),styles['CaptionGuide'])])
                else:
                    style=styles['Text']
                    if indent:style=ParagraphStyle('Indent',parent=style,leftIndent=indent,firstLineIndent=0,bulletIndent=indent-14)
                    result.append(Paragraph(inline(c),style,bulletText=number))
            elif t=='Figure':
                image=c[2][0]['c'][0]['c'];path=SOURCE.parent/image[2][0];im=PILImage.open(path);w,h=im.size
                caption=' '.join(inline(part['c']) for part in c[1][1])
                result.append(KeepTogether([Image(str(path),usable,h*usable/w),Paragraph(caption,styles['CaptionGuide'])]))
            elif t=='CodeBlock':
                lines=c[1].splitlines()
                for line in lines:
                    if pdfmetrics.stringWidth(line,'Mono',7.6)>usable-20:raise ValueError('Code line too wide: '+line)
                result.append(KeepTogether([Preformatted(c[1],styles['CodeGuide'])]))
            elif t=='BulletList':
                for item in c:result.extend(blocks(item,indent+16,'\u2022'))
                result.append(Spacer(1,3))
            elif t=='OrderedList':
                start=c[0][0]
                for i,item in enumerate(c[1]):result.extend(blocks(item,indent+20,str(start+i)+'.'))
                result.append(Spacer(1,3))
            elif t=='Table':
                header=c[3][1];body=[row for group in c[4] for row in group[3]]
                rows=header+body
                count=len(c[2]);labels=[plain(cell[4][0]['c']) if cell[4] else '' for cell in header[0][1]]
                if count==2:weights=[.40,.60] if labels[0]=='Concern' else [.62,.38]
                elif count==3:weights=[.50,.25,.25]
                elif labels[0]=='Row':weights=[.105,.13,.60,.165]
                elif labels[0]=='Natural training iterations':weights=[.21,.14,.17,.48]
                elif labels[0]=='Chosen natural subset':weights=[.28,.10,.22,.40]
                else:weights=[1/count]*count
                table=[]
                for i,row in enumerate(rows):
                    cells=[]
                    for cell in row[1]:
                        content='<br/>'.join(inline(b['c']) for b in cell[4] if b['t'] in ['Plain','Para'])
                        cells.append(Paragraph(content,styles['TableHeadGuide' if i<len(header) else 'TableGuide']))
                    table.append(cells)
                obj=LongTable(table,colWidths=[usable*w for w in weights],repeatRows=len(header),hAlign='LEFT')
                obj.setStyle(TableStyle([('BACKGROUND',(0,0),(-1,len(header)-1),colors.HexColor('#184d58')),('ROWBACKGROUNDS',(0,len(header)),(-1,-1),[colors.white,colors.HexColor('#f2f6f7')]),('VALIGN',(0,0),(-1,-1),'TOP'),('LEFTPADDING',(0,0),(-1,-1),7),('RIGHTPADDING',(0,0),(-1,-1),7),('TOPPADDING',(0,0),(-1,-1),7),('BOTTOMPADDING',(0,0),(-1,-1),7),('LINEBELOW',(0,len(header)-1),(-1,len(header)-1),.5,colors.HexColor('#b5c6cc'))]))
                result.extend([obj,Spacer(1,12)])
            else:raise ValueError('Unsupported block '+t)
        return result
    story.extend(blocks(ast['blocks']))
    doc.multiBuild(story)
    print(PDF)

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--render-only',action='store_true');parser.add_argument('--pdf-python',default=sys.executable);args=parser.parse_args()
    if args.render_only:render()
    else:
        BUILD.mkdir(parents=True,exist_ok=True);prepare()
        subprocess.run([args.pdf_python,str(Path(__file__).resolve()),'--render-only'],check=True)
