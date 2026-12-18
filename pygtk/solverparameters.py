import gi
gi.require_version('Gtk', '3.0')
from gi.repository import Gtk
from gi.repository import Pango
import os.path

CHANGED_COLOR = "#FFFF88"
SOLVERPARAM_BOOL_TRUE = "Yes"
SOLVERPARAM_BOOL_FALSE = "No"

#======================================================
# SOLVER PARAMETERS WINDOW

class SolverParametersWindow:
	def __init__(self,browser,params,name,parent=None):
		if parent==None:
			self.parent = browser
		self.reporter = browser.reporter
		self.params = params
		# SolverParameters is a shallow view of the engine's parameter array.
		# Keep edited values here until the user accepts the dialog.
		self.edits = {}
		self.assets_dir = browser.options.assets_dir
		self.browser=browser
		self.browser.builder.add_objects_from_file(self.browser.glade_file, ["paramswin"])
		self.window = self.browser.builder.get_object("paramswin")
		self.window.set_transient_for(self.parent.window)
		self.window.set_visible(True)
		self.paramdescription = self.browser.builder.get_object("paramdescription1")
		self.paramname = self.browser.builder.get_object("paramname")
		self.solvername = self.browser.builder.get_object("solvername1")

		self.browser.builder.connect_signals(self)

		self.solvername.set_text(name)
		
		self.paramsview = self.browser.builder.get_object("paramsview1")	
		self.otank = {}
		self.paramstore = Gtk.TreeStore(str,str,str,bool,str,int)
		self.paramsview.set_model(self.paramstore)

		# name column
		_renderer0 = Gtk.CellRendererText()
		_col0 = Gtk.TreeViewColumn("Name", _renderer0, text=0, background=4, weight=5)
		self.paramsview.append_column(_col0)

		# value column: 'editable' set by column 3 of the model data.
		_renderer1 = Gtk.CellRendererText()	
		_renderer1.connect('edited',self.on_paramsview_edited)
		_col1 = Gtk.TreeViewColumn("Value", _renderer1, text=1, editable=3, background=4)
		self.paramsview.append_column(_col1)

		# range column
		_renderer2 = Gtk.CellRendererText()
		_col2 = Gtk.TreeViewColumn("Range", _renderer2, text=2, background=4)
		self.paramsview.append_column(_col2)


		self.populate()

		self.paramsview.expand_all()	

	def _value(self, param):
		return self.edits.get(param.getName(), param.getValue())

	def _edit(self, row, param, value):
		name = param.getName()
		if value == param.getValue():
			self.edits.pop(name, None)
		else:
			self.edits[name] = value
		text = str(value)
		if param.isBool():
			text = SOLVERPARAM_BOOL_TRUE if value else SOLVERPARAM_BOOL_FALSE
		self.paramstore.set_value(row, 1, text)
		self.paramstore.set_value(row, 4, CHANGED_COLOR if name in self.edits else "white")

	def on_paramsview_row_activated(self,treeview,path,view_column,*args,**kwargs):
		# get back the object we just clicked

		if path.to_string() not in self.otank:
			return
		
		_iter,_param = self.otank[path.to_string()]

		if _param.isBool():
			self._edit(_iter, _param, not self._value(_param))

	def on_paramsview_button_press_event(self,widget,event):
		if event.button == 1:
			_x = int(event.x)
			_y = int(event.y)
			_time = event.time
			_pathinfo = self.paramsview.get_path_at_pos(_x, _y)
			if _pathinfo != None:
				_path, _col, _cellx, _celly = _pathinfo
				if _path.to_string() not in self.otank:
					return
				_iter, _param = self.otank[_path.to_string()]

				# update the description field
				self.paramdescription.set_text(str(_param.getDescription()))
				self.paramname.set_text(str(_param.getName()))


				if _param.isStr() and _param.getStrOptions():
					menu = self._options_menu(_param, _iter)
					menu.attach_to_widget(self.window, None)
					menu.show_all()
					menu.popup_at_pointer(event)

	def _options_menu(self, param, row):
		menu = Gtk.Menu()
		heading = Gtk.ImageMenuItem("Options")
		heading.set_sensitive(False)
		heading.set_image(Gtk.Image.new_from_file(os.path.join(self.assets_dir, 'folder-open.png')))
		menu.append(heading)
		menu.append(Gtk.SeparatorMenuItem())
		first = None
		current = self._value(param)
		for value in param.getStrOptions():
			if first is None:
				first = item = Gtk.RadioMenuItem.new_with_label(None, value)
			else:
				item = Gtk.RadioMenuItem.new_with_label_from_widget(first, value)
			if value == current:
				item.set_active(True)
			item.connect('toggled', self.on_menu_activate, param, row, value)
			menu.append(item)
		return menu

	def on_menu_activate(self, menuitem, param, row, newvalue):
		if menuitem.get_active():
			self._edit(row, param, newvalue)
	
	def on_paramsview_cursor_changed(self, *args, **kwargs):
		_path, _col = self.paramsview.get_cursor()
		if _path:
		    if _path.to_string() not in self.otank:
			    self.paramdescription.set_text("")
			    self.paramname.set_text("")
			    return
		    _iter, _param = self.otank[_path.to_string()]
		    self.paramdescription.set_text(_param.getDescription())	
		    self.paramname.set_text(_param.getName())
		#self.paramsview.set_cursor(_path,self.paramsview.get_column(1));		

	def on_paramsview_edited(self, renderer, path, newtext, **kwargs):
		row, param = self.otank[path]
		try:
			if param.isInt():
				value = int(newtext)
				if param.isBounded() and not param.getIntLowerBound() <= value <= param.getIntUpperBound():
					raise ValueError
			elif param.isReal():
				value = float(newtext)
				if param.isBounded() and not param.getRealLowerBound() <= value <= param.getRealUpperBound():
					raise ValueError
			elif param.isStr():
				value = newtext
			else:
				return
		except ValueError:
			self.doErrorDialog()
			return
		self._edit(row, param, value)

	def create_row_data(self,p):
		_row = [p.getLabel()];
		if p.isStr():
			_row.extend([p.getStrValue(), str(len(p.getStrOptions()))+" options", True]);
		elif p.isBool():
			if p.getBoolValue():
				_val = SOLVERPARAM_BOOL_TRUE
			else:
				_val = SOLVERPARAM_BOOL_FALSE
			_row.extend([_val,"",False])
		elif p.isReal():
			if not p.isBounded():
				_row.extend([str(p.getRealValue()), "",True])
			else:
				_row.extend([str(p.getRealValue()), "[ "+str(p.getRealLowerBound())+", "+str(p.getRealUpperBound())+" ]",True])
		elif p.isInt():
			if not p.isBounded():
				_row.extend([str(p.getIntValue()), "", True])
			else:
				_row.extend([str(p.getIntValue()), "[ "+str(p.getIntLowerBound())+", "+str(p.getIntUpperBound())+" ]", True])

		else:
			raise RuntimeError("invalid type")

		_row.extend(["white",Pango.Weight.NORMAL])
		return _row;
		
	def populate(self):
		# Fill the paramstore with data
		
		data = {}
		for i in self.params:
			if i.getPage() not in data:
				data[i.getPage()] = {}
			data[i.getPage()][i.getNumber()] = i;

		_pagenum = 1;
		for _page in sorted(data.keys()):
			if len(list(data[_page].keys())):
				_pageiter = self.paramstore.append( None, ["Page "+str(_pagenum), "", "", False, "white", Pango.Weight.BOLD])
				for _number in sorted(data[_page].keys()):
					_param = data[_page][_number]
					_piter = self.paramstore.append( _pageiter, self.create_row_data(_param) )
					_path = self.paramstore.get_path(_piter)
					self.otank[ _path.to_string() ] = (_piter, _param)
				_pagenum = _pagenum + 1

	def doErrorDialog(self,msg=None):
		_dialog = Gtk.Dialog("Out of bounds", parent=self.window, flags=Gtk.DialogFlags.MODAL, buttons=(Gtk.STOCK_OK, Gtk.ResponseType.OK) )	
		if msg:
			_label = Gtk.Label(label=msg)
		else:
			_label = Gtk.Label(label="Please enter a value that is within the\ndisplayed upper and lower bounds")

		_dialog.vbox.pack_start(_label, True, True, 0)
		_label.show()
		_dialog.run()
		_dialog.destroy()

	def run(self):
		_res = self.window.run()
		self.window.destroy()
		if _res == Gtk.ResponseType.OK:
			for param in self.params:
				if param.getName() in self.edits:
					param.setValue(self.edits[param.getName()])
		return _res
