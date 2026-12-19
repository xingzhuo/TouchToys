using System;
using System.Collections.Generic;
using System.Text.RegularExpressions;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Markup;

namespace TouchAssistant.UI;

// Recycled native rows keep long release histories inexpensive to display.
internal sealed class DocumentView : ListView
{
    private sealed record Paragraph(string Text, double Size, Thickness Spacing);
    public DocumentView(string text)
    {
        SelectionMode=ListViewSelectionMode.None;
        IsItemClickEnabled=false;
        Padding=new Thickness(20,0,20,28);
        ItemTemplate=(DataTemplate)XamlReader.Load("""
            <DataTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">
                <TextBlock Text="{Binding Text}" FontSize="{Binding Size}" Margin="{Binding Spacing}"
                    TextWrapping="Wrap" IsTextSelectionEnabled="True" />
            </DataTemplate>
            """);
        var style=new Style(typeof(ListViewItem));
        style.Setters.Add(new Setter(Control.HorizontalContentAlignmentProperty,HorizontalAlignment.Stretch));
        style.Setters.Add(new Setter(Control.PaddingProperty,new Thickness(0)));
        ItemContainerStyle=style;
        var paragraphs=new List<Paragraph>();
        bool code=false;
        foreach(string raw in text.Replace("\r","").Split('\n'))
        {
            string line=raw.Trim();
            if(line.StartsWith("```",StringComparison.Ordinal)){code=!code;continue;}
            if(line.Length==0||line=="---")continue;
            int heading=0;
            if(!code){while(heading<line.Length&&line[heading]=='#')heading++;if(heading>0&&heading<line.Length&&line[heading]==' ')line=line[(heading+1)..];else heading=0;}
            if(!code){line=Regex.Replace(line,@"\[([^\]]+)\]\(([^)]+)\)","$1（$2）");line=line.Replace("**","").Replace("`","");if(line.StartsWith("- ")||line.StartsWith("* "))line="•  "+line[2..];}
            paragraphs.Add(new(line,heading==1?28:heading==2?22:heading>2?18:15,new Thickness(0,heading>0?20:3,0,heading>0?8:7)));
        }
        ItemsSource=paragraphs;
    }
}
